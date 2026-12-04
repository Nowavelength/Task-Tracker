// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/rendertarget.h"
#include "core/renderviewport.h"
#include "effect/effect.h"
#include "effect/effecthandler.h"
#include "effect/effectwindow.h"
#include "wayland/layershell_v1.h"
#include "wayland/surface.h"
#include "wayland_server.h"
#include "opengl/glutils.h"
#include "scene/backgroundeffectitem.h"

#include <QFile>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace KWin
{

namespace
{
constexpr int maxStateBytes = 4096;
constexpr int maxPanes = 12;
constexpr int maxCaptureSize = 2048;
constexpr int sampleReach = 80;
constexpr double maxEdgeSoftness = 3.0;

struct Pane
{
    RectF rect;
    RectF paintRect;
    double radius;
    double opacity;
    double edgeSoftness;

    bool operator==(const Pane &) const = default;
};

struct Buffer
{
    std::unique_ptr<GLTexture> texture;
    std::unique_ptr<GLFramebuffer> framebuffer;

    bool allocate(GLenum format, const QSize &size)
    {
        auto newTexture = GLTexture::allocate(format, size);
        if (!newTexture) {
            return false;
        }
        newTexture->setFilter(GL_LINEAR);
        newTexture->setWrapMode(GL_CLAMP_TO_EDGE);
        auto newFramebuffer = std::make_unique<GLFramebuffer>(newTexture.get());
        if (!newFramebuffer->valid()) {
            return false;
        }
        framebuffer = std::move(newFramebuffer);
        texture = std::move(newTexture);
        return true;
    }
};

struct Capture
{
    Rect rect;
    Buffer backdrop;
    Buffer frost;
    Region populated;
};

struct Tracker
{
    QString stateFile;
    QList<Pane> panes;
    RectF bounds;
    RectF captureBounds;
    std::unique_ptr<BackgroundEffectItem> damageItem;
    std::unordered_map<RenderView *, Capture> captures;
};

QList<Pane> readPanes(const QString &path, const QSizeF &windowSize)
{
    const QByteArray encodedPath = QFile::encodeName(path);
    const int fd = open(encodedPath.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        return {};
    }
    QFile file;
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        close(fd);
        return {};
    }
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != geteuid() || info.st_size > maxStateBytes) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.read(maxStateBytes + 1));
    if (!doc.isArray() || doc.array().size() > maxPanes) {
        return {};
    }
    const RectF windowRect(QPointF(0, 0), windowSize);
    QList<Pane> panes;
    for (const QJsonValue &value : doc.array()) {
        const QJsonArray row = value.toArray();
        if ((row.size() != 6 && row.size() != 7) || !std::ranges::all_of(row, [](const QJsonValue &number) {
                return number.isDouble() && std::isfinite(number.toDouble());
            })) {
            return {};
        }
        const RectF rect(row[0].toDouble(), row[1].toDouble(), row[2].toDouble(), row[3].toDouble());
        const double radius = row[4].toDouble();
        const double opacity = row[5].toDouble();
        const double edgeSoftness = row.size() == 7 ? row[6].toDouble() : 0.0;
        if (rect.isEmpty() || !windowRect.contains(rect) || radius < 0.0 || opacity < 0.0 || opacity > 1.0
            || edgeSoftness < 0.0 || edgeSoftness > maxEdgeSoftness) {
            return {};
        }
        if (opacity > 0.0) {
            const RectF paintRect = edgeSoftness > 0.0
                ? rect.grownBy(QMarginsF(0, edgeSoftness, 0, edgeSoftness)) & windowRect
                : rect;
            panes.append(Pane{rect, paintRect, radius, opacity, edgeSoftness});
        }
    }
    return panes;
}

void appendQuad(QList<GLVertex2D> &vertices, const RectF &position, const RectF &sample)
{
    const GLVertex2D tl{{float(position.left()), float(position.top())}, {float(sample.left()), float(sample.top())}};
    const GLVertex2D tr{{float(position.right()), float(position.top())}, {float(sample.right()), float(sample.top())}};
    const GLVertex2D bl{{float(position.left()), float(position.bottom())}, {float(sample.left()), float(sample.bottom())}};
    const GLVertex2D br{{float(position.right()), float(position.bottom())}, {float(sample.right()), float(sample.bottom())}};
    vertices.append({tl, br, bl, tl, tr, br});
}
} // namespace

class TaskTrackerGlass final : public Effect
{
    Q_OBJECT

public:
    TaskTrackerGlass()
    {
        const auto *shell = waylandServer()->findChild<LayerShellV1Interface *>();
        if (!shell || !effects->makeOpenGLContextCurrent()) {
            return;
        }
        const auto readShader = [](const QString &name) {
            QFile source(QStringLiteral(":/tasktrackerglass-reference/") + name);
            return source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray();
        };
        const auto vertex = readShader(QStringLiteral("glass.vert"));
        auto *manager = ShaderManager::instance();
        const auto sampling = QByteArrayLiteral("#version 140\n") + readShader(QStringLiteral("sampling.glsl"));
        m_frost = manager->generateCustomShader(ShaderTrait::MapTexture, vertex, sampling + readShader(QStringLiteral("frost.frag")));
        m_glass = manager->generateCustomShader(ShaderTrait::MapTexture, vertex, sampling + readShader(QStringLiteral("glass.frag")));
        if (!m_frost || !m_glass) {
            qWarning("Task Tracker Glass could not compile its shaders.");
            return;
        }
        m_valid = true;
        connect(shell, &LayerShellV1Interface::surfaceCreated, this, [this](LayerSurfaceV1Interface *layer) {
            if (layer->scope() == QStringLiteral("task-tracker-glass") && layer->layer() == LayerSurfaceV1Interface::OverlayLayer) {
                auto *surface = layer->surface();
                m_trackerSurfaces.insert(surface);
                connect(layer, &LayerSurfaceV1Interface::aboutToBeDestroyed, this, [this, surface] {
                    m_trackerSurfaces.remove(surface);
                });
            }
        });
        connect(effects, &EffectsHandler::windowAdded, this, &TaskTrackerGlass::addWindow);
        connect(effects, &EffectsHandler::windowDeleted, this, &TaskTrackerGlass::removeWindow);
        connect(effects, &EffectsHandler::viewRemoved, this, [this](RenderView *view) {
            effects->makeOpenGLContextCurrent();
            for (auto &[window, tracker] : m_windows) {
                tracker.captures.erase(view);
            }
        });
        connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
            for (auto &[window, tracker] : m_windows) {
                if (tracker.stateFile == path) {
                    refresh(window, tracker);
                }
            }
        });
    }

    ~TaskTrackerGlass() override
    {
        effects->makeOpenGLContextCurrent();
        for (const auto &[window, tracker] : m_windows) {
            effects->addRepaint(tracker.bounds.translated(window->pos()));
        }
    }

    static bool supported()
    {
        return effects->isOpenGLCompositing() && waylandServer();
    }

    bool valid() const { return m_valid; }

    QString debug(const QString &parameter) const override
    {
        if (m_valid && parameter == QStringLiteral("tracker-edge-softness")) {
            return QStringLiteral("1");
        }
        return Effect::debug(parameter);
    }

    bool isActive() const override
    {
        return m_valid && !m_windows.empty() && !effects->isScreenLocked();
    }

    int requestedEffectChainPosition() const override { return 20; }
    bool blocksDirectScanout() const override
    {
        return isActive() && std::ranges::any_of(m_windows, [](const auto &entry) {
            return !entry.second.panes.isEmpty();
        });
    }

    void prePaintScreen(ScreenPrePaintData &data) override
    {
        m_view = data.view;
        effects->prePaintScreen(data);
    }

    void prePaintWindow(RenderView *view, EffectWindow *window, WindowPrePaintData &data) override
    {
        const auto it = m_windows.find(window);
        if (it != m_windows.end() && !it->second.panes.isEmpty()) {
            data.setTranslucent();
        }
        effects->prePaintWindow(view, window, data);
    }

    void drawWindow(const RenderTarget &target, const RenderViewport &viewport, EffectWindow *window, int mask,
                    const Region &deviceDamage, WindowPaintData &data) override
    {
        const auto it = m_windows.find(window);
        if (it != m_windows.end() && target.framebuffer() && !(mask & PAINT_WINDOW_TRANSFORMED)
            && !effects->activeFullScreenEffect() && !(data.xTranslation() || data.yTranslation())
            && data.xScale() == 1.0 && data.yScale() == 1.0) {
            renderGlass(target, viewport, window, deviceDamage, data, it->second);
        }
        effects->drawWindow(target, viewport, window, mask, deviceDamage, data);
    }

private:
    void addWindow(EffectWindow *window)
    {
        if (!m_trackerSurfaces.contains(window->surface()) || window->pid() <= 0 || m_windows.contains(window)) {
            return;
        }
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        if (runtime.isEmpty()) {
            return;
        }
        auto &tracker = m_windows[window];
        tracker.stateFile = runtime + QStringLiteral("/task-tracker-glass-%1.json").arg(window->pid());
        connect(window, &EffectWindow::windowDamaged, this, [this](EffectWindow *w) {
            if (const auto it = m_windows.find(w); it != m_windows.end()) {
                refresh(w, it->second);
            }
        });
        refresh(window, tracker);
    }

    void removeWindow(EffectWindow *window)
    {
        const auto it = m_windows.find(window);
        if (it == m_windows.end()) {
            return;
        }
        if (m_watcher.files().contains(it->second.stateFile)) {
            m_watcher.removePath(it->second.stateFile);
        }
        effects->makeOpenGLContextCurrent();
        m_windows.erase(it);
    }

    void refresh(EffectWindow *window, Tracker &tracker)
    {
        const QList<Pane> panes = readPanes(tracker.stateFile, window->size());
        if (!m_watcher.files().contains(tracker.stateFile) && QFile::exists(tracker.stateFile)) {
            m_watcher.addPath(tracker.stateFile);
        }
        if (panes == tracker.panes) {
            return;
        }
        const RectF previous = tracker.bounds;
        tracker.panes = panes;
        tracker.bounds = {};
        tracker.captureBounds = {};
        for (const Pane &pane : panes) {
            tracker.bounds |= pane.paintRect;
            tracker.captureBounds |= pane.rect;
        }
        if (tracker.bounds.isEmpty()) {
            tracker.damageItem.reset();
        } else {
            if (!tracker.damageItem) {
                tracker.damageItem = std::make_unique<BackgroundEffectItem>(window->windowItem());
            }
            tracker.damageItem->setPixelsToExpandRepaintsBelowOpaqueRegions(sampleReach);
            tracker.damageItem->setEffectBoundingRect(tracker.bounds);
        }
        effects->addRepaint((previous | tracker.bounds).translated(window->pos()));
    }

    void renderGlass(const RenderTarget &target, const RenderViewport &viewport, EffectWindow *window,
                     const Region &deviceDamage, WindowPaintData &data, Tracker &tracker)
    {
        if (tracker.panes.isEmpty()) {
            return;
        }
        const float windowOpacity = window->opacity() * data.opacity();
        const RectF paintBounds = tracker.bounds.translated(window->pos()) & viewport.renderRect();
        const RectF captureBounds = tracker.captureBounds.translated(window->pos()) & viewport.renderRect();
        // Keep the backdrop crop stable as softness changes. An adjoining output may only see the fringe.
        const Rect crop = (captureBounds.isEmpty() ? paintBounds : captureBounds).roundedOut();
        const Region damage = deviceDamage & viewport.mapToDeviceCoordinatesAligned(paintBounds.roundedOut()) & viewport.deviceRect();
        if (windowOpacity <= 0.0f || damage.isEmpty() || crop.width() > maxCaptureSize || crop.height() > maxCaptureSize) {
            return;
        }

        auto &capture = tracker.captures[m_view];
        const GLenum format = target.texture() ? target.texture()->internalFormat() : GL_RGBA8;
        if (!capture.backdrop.texture || capture.backdrop.texture->size() != crop.size()
            || capture.backdrop.texture->internalFormat() != format) {
            if (!capture.backdrop.allocate(format, crop.size()) || !capture.frost.allocate(format, crop.size())) {
                capture = {};
                return;
            }
            capture.rect = {};
        }
        if (capture.rect != crop) {
            capture.rect = crop;
            capture.populated = {};
            GLFramebuffer::pushFramebuffer(capture.backdrop.framebuffer.get());
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            GLFramebuffer::popFramebuffer();
        }

        // Copy only pixels painted by the scene beneath this layer. Untouched pixels stay
        // cached, because the output buffer there may still contain a previous glass frame.
        const Region sourceDamage = viewport.mapFromDeviceCoordinatesContained(damage) & crop;
        for (const Rect &rect : sourceDamage.rects()) {
            if (capture.backdrop.framebuffer->blitFromRenderTarget(target, viewport, rect, rect.translated(-crop.topLeft()))) {
                capture.populated |= rect;
            }
        }
        if (capture.populated.isEmpty()) {
            return;
        }

        const GLboolean blending = glIsEnabled(GL_BLEND);
        glDisable(GL_BLEND);
        glActiveTexture(GL_TEXTURE0);
        GLVertexBuffer *vbo = GLVertexBuffer::streamingBuffer();
        const RectF localCrop(0, 0, crop.width(), crop.height());
        const QVector2D textureSize(crop.width(), crop.height());
        {
            GLFramebuffer::pushFramebuffer(capture.frost.framebuffer.get());
            const ShaderBinder binder(m_frost.get());
            QMatrix4x4 projection;
            projection.ortho(QRectF(localCrop));
            m_frost->setUniform("modelViewProjectionMatrix", projection);
            m_frost->setUniform("sourceTexture", 0);
            m_frost->setUniform("textureSize", textureSize);
            QList<GLVertex2D> vertices;
            appendQuad(vertices, localCrop, localCrop);
            capture.backdrop.texture->bind();
            vbo->setVertices(vertices);
            vbo->bindArrays();
            vbo->draw(GL_TRIANGLES, 0, vertices.size());
            vbo->unbindArrays();
            GLFramebuffer::popFramebuffer();
        }

        const ShaderBinder binder(m_glass.get());
        m_glass->setUniform("modelViewProjectionMatrix", viewport.projectionMatrix());
        m_glass->setUniform("sourceTexture", 0);
        m_glass->setUniform("textureSize", textureSize);
        capture.frost.texture->bind();
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        const QPoint deviceOffset = viewport.scaledRenderRect().topLeft() - viewport.renderOffset();
        for (const Pane &pane : std::as_const(tracker.panes)) {
            const RectF paneRect = pane.rect.translated(window->pos());
            const Region visible = damage & viewport.mapToDeviceCoordinatesAligned(pane.paintRect.translated(window->pos()));
            if (visible.isEmpty()) {
                continue;
            }
            QList<GLVertex2D> vertices;
            for (const Rect &deviceRect : visible.rects()) {
                const RectF sample = viewport.mapFromDeviceCoordinates(RectF(deviceRect)).translated(-crop.topLeft());
                appendQuad(vertices, RectF(deviceRect.translated(deviceOffset)), sample);
            }
            const QPointF fromCrop = paneRect.topLeft() - QPointF(crop.topLeft());
            m_glass->setUniform("paneOrigin", QVector2D(fromCrop));
            m_glass->setUniform("paneSize", QVector2D(paneRect.width(), paneRect.height()));
            m_glass->setUniform("cornerRadius", pane.radius);
            m_glass->setUniform("opacity", pane.opacity * windowOpacity);
            m_glass->setUniform("edgeSoftness", pane.edgeSoftness);
            vbo->setVertices(vertices);
            vbo->bindArrays();
            vbo->draw(GL_TRIANGLES, 0, vertices.size());
            vbo->unbindArrays();
        }
        if (!blending) {
            glDisable(GL_BLEND);
        }
    }

    bool m_valid = false;
    RenderView *m_view = nullptr;
    QFileSystemWatcher m_watcher;
    QSet<SurfaceInterface *> m_trackerSurfaces;
    std::unique_ptr<GLShader> m_frost;
    std::unique_ptr<GLShader> m_glass;
    std::unordered_map<EffectWindow *, Tracker> m_windows;
};

class TaskTrackerGlassFactory final : public EffectPluginFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID EffectPluginFactory_iid FILE "metadata.json")
    Q_INTERFACES(KPluginFactory)

public:
    bool isSupported() const override { return TaskTrackerGlass::supported(); }
    bool enabledByDefault() const override { return false; }

    Effect *createEffect() const override
    {
        auto effect = std::make_unique<TaskTrackerGlass>();
        return effect->valid() ? effect.release() : nullptr;
    }
};

} // namespace KWin

#include "effect.moc"
