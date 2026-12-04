#include "glass-underlay.h"
#include "tasks.h"

#include <KWindowEffects>
#include <LayerShellQt/Window>

#include <QAbstractButton>
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QDeadlineTimer>
#include <QDir>
#include <QGraphicsOpacityEffect>
#include <QImageReader>
#include <QLineEdit>
#include <QLockFile>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QVariantAnimation>

#include <cmath>
#include <functional>
#include <numbers>

namespace {
constexpr int originX = 655;
constexpr int originY = 54;
constexpr int visibleRows = 4;
constexpr int rowHeight = 51;
constexpr int descriptionLeaveDelay = 280;

constexpr QRect box(int x, int y, int width, int height)
{
    return {x - originX, y - originY, width, height};
}

const QRect listBox = box(784, 56, 371, 283);
const QRect listViewport = box(801, 123, 340, visibleRows * rowHeight);
const QRect detailBox = box(810, 357, 319, 88);
const QRect progressBox = box(821, 396, 213, 38);
const QRect checklistBox = box(665, 279, 305, 259);
const QRect checklistAdd = box(901, 472, 54, 54);
const QRect checklistDot = box(979, 373, 14, 14);
const QRect deleteDot = box(1017, 373, 14, 14);
const QRect detailHintBox = box(821, 366, 149, 28);
const QRect compactBox = box(878, 54, 183, 47);
const QRect compactDotsBox = box(893, 66, 96, 24);
const QRect composerBox = box(810, 357, 319, 188);
const QRect markBox = box(1049, 365, 72, 72);
const QRect addDot = box(1102, 75, 14, 14);
const QRect addCircle = box(1082, 67, 62, 62);

const QColor green(23, 213, 54, 153);
const QColor red(255, 0, 0, 204);
const QColor orange(231, 81, 26);

QRectF interpolate(const QRectF &from, const QRectF &to, qreal amount)
{
    return {from.topLeft() + (to.topLeft() - from.topLeft()) * amount,
            from.size() + (to.size() - from.size()) * amount};
}

QTransform fitComposition(const QRectF &source, const QRectF &surface)
{
    const qreal scale = std::min(surface.width() / source.width(), surface.height() / source.height());
    QTransform transform;
    transform.translate(surface.center().x(), surface.center().y());
    transform.scale(scale, scale);
    transform.translate(-source.center().x(), -source.center().y());
    return transform;
}

qreal value(const QVariantAnimation &animation)
{
    return animation.currentValue().toReal();
}

void animateTo(QVariantAnimation &animation, qreal target, int duration)
{
    if (animation.state() == QAbstractAnimation::Running && animation.endValue().toReal() == target)
        return;
    const qreal current = value(animation);
    if (qFuzzyCompare(current, target)) {
        animation.stop();
        return;
    }
    animation.stop();
    {
        const QSignalBlocker block(&animation);
        animation.setDuration(duration);
        animation.setStartValue(current);
        animation.setEndValue(target);
        animation.setCurrentTime(0);
    }
    animation.start();
}

void place(QVariantAnimation &animation, qreal position)
{
    animation.stop();
    const QSignalBlocker block(&animation);
    animation.setStartValue(position);
    animation.setEndValue(position);
    animation.setCurrentTime(0);
}

qreal fade(qreal start, qreal end, qreal progress)
{
    const qreal t = std::clamp((progress - start) / (end - start), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

class PanelSpring : public QAbstractAnimation {
public:
    explicit PanelSpring(int milliseconds = 380) : time(milliseconds) {}
    std::function<void()> changed;

    int duration() const override { return time; }
    qreal progress() const { return current; }
    qreal motionBlur() const { return fade(.035, 1, std::abs(velocity) * std::numbers::e / damping()); }

    void snap(qreal target)
    {
        stop();
        current = end = target;
        velocity = 0;
    }

    void retarget(qreal target)
    {
        if (target == end)
            return;
        stop();
        startPosition = current;
        startVelocity = velocity;
        end = target;
        start();
    }

protected:
    void updateCurrentTime(int ms) override
    {
        const qreal rate = damping();
        const qreal t = ms / 1000.0;
        const qreal displacement = startPosition - end;
        const qreal slope = startVelocity + rate * displacement;
        const qreal decay = std::exp(-rate * t);
        const qreal position = end + (displacement + slope * t) * decay;
        if (ms >= duration()) {
            current = end;
            velocity = 0;
        } else {
            current = std::clamp(position, 0.0, 1.0);
            velocity = position == current ? (slope - rate * (displacement + slope * t)) * decay : 0;
        }
        if (changed)
            changed();
    }

private:
    qreal damping() const { return 8360.0 / time; }

    const int time;
    qreal current = 0;
    qreal velocity = 0;
    qreal startPosition = 0;
    qreal startVelocity = 0;
    qreal end = 0;
};

class PanelMotionBlur {
public:
    void paint(QPainter &target, const QRect &bounds, qreal reach, auto draw)
    {
        if (reach == 0) {
            draw(target);
            return;
        }

        const qreal dpr = target.device()->devicePixelRatioF();
        const QSize pixels(qCeil(bounds.width() * dpr), qCeil(bounds.height() * dpr));
        if (sharp.size() != pixels || sharp.devicePixelRatio() != dpr) {
            sharp = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
            softened = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
            sharp.setDevicePixelRatio(dpr);
        }
        sharp.fill(Qt::transparent);
        {
            QPainter layer(&sharp);
            layer.setRenderHints(target.renderHints());
            layer.translate(-bounds.topLeft());
            draw(layer);
        }
        softened.fill(Qt::transparent);
        {
            QPainter blend(&softened);
            // Add premultiplied samples so transparent edges retain their original tint.
            blend.setCompositionMode(QPainter::CompositionMode_Plus);
            const auto sample = [&](int offset, qreal weight) {
                blend.setOpacity(weight);
                blend.drawImage(sharp.rect().translated(0, offset), sharp, sharp.rect());
            };
            // The raster blit rounds translations. Split fractional shifts across adjacent pixel rows.
            constexpr qreal sideWeight = .22;
            const qreal pixelReach = reach * dpr;
            const int inner = qFloor(pixelReach);
            const qreal fraction = pixelReach - inner;
            sample(0, 1 - 2 * sideWeight * (inner == 0 ? fraction : 1));
            if (inner > 0) {
                sample(-inner, sideWeight * (1 - fraction));
                sample(inner, sideWeight * (1 - fraction));
            }
            if (fraction > 0) {
                sample(-inner - 1, sideWeight * fraction);
                sample(inner + 1, sideWeight * fraction);
            }
        }
        target.drawImage(QRectF(bounds.topLeft(), sharp.deviceIndependentSize()), softened, softened.rect());
    }

private:
    QImage sharp;
    QImage softened;
};

enum class GlassMode { Standard, Refractive, Motion };

struct GlassPane {
    QRectF rect;
    qreal radius;
    qreal opacity = 1;
    qreal motionBlur = 0;
};

struct GlassReveal {
    explicit GlassReveal(int duration, QPointF start = {}) : motion(duration), origin(start) {}

    GlassPane pane(const QRectF &target, qreal radius) const
    {
        const qreal t = motion.progress();
        const QRectF seed(origin - QPointF(6, 6), QSizeF(12, 12));
        const auto across = interpolate(seed, target, t);
        const auto down = interpolate(seed, target, fade(.08, 1, t));
        const QRectF bounds(across.x(), down.y(), across.width(), down.height());
        const qreal roundness = std::min({34.0, bounds.width() / 2, bounds.height() / 2});
        return {bounds, std::lerp(roundness, radius, fade(.40, 1, t)), fade(0, .68, t), 1.4 * motion.motionBlur()};
    }

    qreal contentOpacity() const { return fade(.31, .90, motion.progress()); }

    PanelSpring motion;
    QPointF origin;
};

QFont face(const char *family, const char *style, int size)
{
    QFont font(QString::fromLatin1(family));
    font.setStyleName(QString::fromLatin1(style));
    font.setPixelSize(size);
    return font;
}

QFont display(const char *style, int size)
{
    return face("Clash Display", style, size);
}

QFont heading(const char *style, int size)
{
    return face("Cottorway Typeface", style, size);
}

void label(QPainter &p, QRectF bounds, const QString &text, const QFont &font,
           const QColor &color = Qt::white, bool centered = false)
{
    p.setFont(font);
    p.setPen(color);
    const QFontMetricsF metrics(font);
    const qreal x = centered ? bounds.center().x() - metrics.horizontalAdvance(text) / 2 : bounds.x();
    const qreal y = bounds.center().y() + (metrics.ascent() - metrics.descent()) / 2;
    p.drawText(QPointF(x, y), text);
}

QString shortened(const QString &text, const QFont &font, int width)
{
    const QFontMetrics metrics(font);
    if (metrics.horizontalAdvance(text) <= width)
        return text;

    // Figma uses three full stops. Elide first to keep grapheme boundaries intact.
    QString result = metrics.elidedText(text, Qt::ElideRight,
        width - metrics.horizontalAdvance(QStringLiteral("...")) + metrics.horizontalAdvance(QChar(0x2026)));
    if (result.endsWith(QChar(0x2026)))
        result.chop(1);
    return result + QStringLiteral("...");
}

void asset(QPainter &p, const char *name, qreal x, qreal y, qreal width, qreal height, int angle = 0)
{
    static QHash<QString, QPixmap> images;
    const qreal dpr = p.device()->devicePixelRatioF();
    const QSize pixels(qCeil(width * dpr), qCeil(height * dpr));
    const QString key = QStringLiteral("%1@%2x%3").arg(QString::fromLatin1(name)).arg(pixels.width()).arg(pixels.height());
    auto found = images.constFind(key);
    if (found == images.cend()) {
        QImageReader reader(QStringLiteral(":/assets/%1.svg").arg(QString::fromLatin1(name)));
        reader.setScaledSize(pixels);
        found = images.insert(key, QPixmap::fromImage(reader.read()));
    }

    p.save();
    p.translate(x - originX, y - originY);
    if (angle)
        p.rotate(angle);
    p.drawPixmap(QRectF(0, 0, width, height), *found, QRectF(found->rect()));
    p.restore();
}

QPainterPath roundedPath(const QRectF &rect, qreal radius)
{
    QPainterPath path;
    path.addRoundedRect(rect, radius, radius);
    return path;
}

QList<Task> examples()
{
    return {
        {QStringLiteral("First Task Do this First"), {}, 100, false, {}},
        {QStringLiteral("second Task Do this ..."),
         QStringLiteral("second Task do this here this should suppost .md btw  so i should be able to write **bold** "
                        "and get it bold i mean  u know .md better then me also the second task wriiten is writen by "
                        "user its not nesesary to write that this has to be scrolable"),
         0, true, {{QStringLiteral("sub task 1"), true}, {QStringLiteral("sub task 2"), false},
                   {QStringLiteral("sub task 3"), false}, {QStringLiteral("sub task 4"), false}}},
        {QStringLiteral("Third Task Do this t..."), {}, 0, false, {}},
        {QStringLiteral("4th Task Do this her..."), {}, 0, false, {}},
    };
}

class Hit : public QAbstractButton {
public:
    std::function<void(bool)> hover;

    explicit Hit(QWidget *parent) : QAbstractButton(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
    }

    QPointF pointerIn(const QWidget *widget) const
    {
        return mapTo(widget, pointer.value_or(QRectF(rect()).center()));
    }

protected:
    void enterEvent(QEnterEvent *event) override
    {
        pointer = event->position();
        if (hover)
            hover(true);
    }

    void leaveEvent(QEvent *) override
    {
        pointer.reset();
        if (hover)
            hover(false);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        pointer = event->position();
        QAbstractButton::mouseMoveEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        pointer = event->position();
        QAbstractButton::mousePressEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        if (hasFocus() && (QApplication::focusWidget() == this) && keyboardFocus) {
            QPainter p(this);
            p.setPen(QPen(QColor(255, 255, 255, 180), 1, Qt::DotLine));
            p.drawRoundedRect(rect().adjusted(1, 1, -2, -2), 5, 5);
        }
    }

    void focusInEvent(QFocusEvent *event) override
    {
        keyboardFocus = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
        QAbstractButton::focusInEvent(event);
        update();
    }

private:
    bool keyboardFocus = false;
    std::optional<QPointF> pointer;
};

class Tracker : public QWidget {
public:
    Tracker(QList<Task> initial, QString path, GlassMode glass = GlassMode::Standard)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
          tasks(std::move(initial)), taskFile(std::move(path)), glassMode(glass)
    {
        setWindowTitle(QStringLiteral("Task Tracker"));
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(610, 503);

        hoverDelay.setSingleShot(true);
        connect(&hoverDelay, &QTimer::timeout, this, [this] { showDescription(); });
        hideDelay.setSingleShot(true);
        connect(&hideDelay, &QTimer::timeout, this, [this] {
            if (hoveredTask != descriptionTask && !tipHovered)
                closeDescription();
        });
        compactHover.setSingleShot(true);
        connect(&compactHover, &QTimer::timeout, this, [this] { restore(true); });
        compactSnap.setSingleShot(true);
        connect(&compactSnap, &QTimer::timeout, this, [this] { scrollCompact(qRound(compactAim)); });
        previewExit.setSingleShot(true);
        connect(&previewExit, &QTimer::timeout, this, [this] {
            if (hoverPreview)
                minimize();
        });

        checklistCover = new QWidget(this);
        checklistCover->setGeometry(checklistBox);
        checklistCover->hide();
        tipCover = new QWidget(this);
        tipCover->installEventFilter(this);
        tipOpacity = new QGraphicsOpacityEffect(tipCover);
        tipOpacity->setOpacity(0);
        tipCover->setGraphicsEffect(tipOpacity);
        tipCover->hide();
        tip = new QTextEdit(tipCover);
        tip->setReadOnly(true);
        tip->setFrameShape(QFrame::NoFrame);
        tip->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tip->setFocusPolicy(Qt::NoFocus);
        tip->setStyleSheet(QStringLiteral("QTextEdit { background: transparent; color: white; }"));
        tip->installEventFilter(this);
        tip->viewport()->installEventFilter(this);

        QEasingCurve settle(QEasingCurve::BezierSpline);
        settle.addCubicBezierSegment(QPointF(.22, .82), QPointF(.24, 1), QPointF(1, 1));
        for (auto *spring : {&collapse, &detailMotion, &markPress, &checklistReveal.motion,
                             &tipReveal.motion, &checklistHint.motion, &deleteHint.motion})
            spring->changed = [this] { refreshFrame(); };
        for (auto *motion : {&compactMotion, &addMotion, &shiftMotion, &markMode}) {
            motion->setStartValue(0.0);
            motion->setEndValue(0.0);
            motion->setEasingCurve(settle);
            connect(motion, &QVariantAnimation::valueChanged, this, [this] { refreshFrame(); });
        }
        QEasingCurve markEasing(QEasingCurve::BezierSpline);
        markEasing.addCubicBezierSegment(QPointF(.42, 0), QPointF(.58, 1), QPointF(1, 1));
        markMode.setEasingCurve(markEasing);
        markPulse.setDuration(235);
        markPulse.setKeyValues({{0, 0.0}, {.28, 1.0}, {1, 0.0}});
        connect(&markPulse, &QVariantAnimation::valueChanged, this, [this] { refreshFrame(); });

        auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        connect(escape, &QShortcut::activated, this, [this] {
            if (editMode != None)
                cancelEdit();
            else if (deleting) {
                deleting = false;
                rebuild();
            } else if (checklist) {
                checklist = false;
                rebuild();
            } else {
                minimize();
            }
        });

        auto *quit = new QShortcut(QKeySequence::Quit, this);
        connect(quit, &QShortcut::activated, this, &QWidget::close);
        auto *rename = new QShortcut(QKeySequence(Qt::Key_F2), this);
        connect(rename, &QShortcut::activated, this, [this] {
            if (selected >= 0 && !minimized && editMode == None)
                beginEdit(Rename);
        });
        rebuild();
    }

    ~Tracker() override
    {
        if (!glassPath.isEmpty())
            QFile::remove(glassPath);
    }

    void showOverlay(bool useLayer)
    {
        auto *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();

        winId();
        if (screen)
            windowHandle()->setScreen(screen);

        if (useLayer) {
            if (glassMode != GlassMode::Standard) {
                const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
                if (!runtime.isEmpty())
                    glassPath = QDir(runtime).filePath(QStringLiteral("task-tracker-glass-%1.json")
                        .arg(QCoreApplication::applicationPid()));
            }
            auto *layer = LayerShellQt::Window::get(windowHandle());
            layer->setScope(glassPath.isEmpty() ? QStringLiteral("task-tracker") : QStringLiteral("task-tracker-glass"));
            layer->setLayer(LayerShellQt::Window::LayerOverlay);
            layer->setAnchors(LayerShellQt::Window::AnchorTop);
            layer->setExclusiveZone(-1);
            layer->setDesiredSize(size());
            // The reference desktop begins at y=17, 37 px above the compact strip.
            layer->setMargins(QMargins(0, 37, 0, 0));
            layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
            layer->setActivateOnShow(false);
            if (screen)
                layer->setScreen(screen);
        } else if (screen) {
            const auto available = screen->availableGeometry();
            move(available.center().x() - width() / 2, available.top() + 12);
        }

        shape();
        show();
        QTimer::singleShot(150, this, [this] { shape(); });
    }

    void reveal()
    {
        interacted = false;
        restore();
        if (!isVisible())
            show();
        if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland")))
            raise();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        if (checklistReveal.motion.progress() > 0 || tipReveal.motion.progress() > 0
            || checklistHint.motion.progress() > 0 || deleteHint.motion.progress() > 0 || hasComposer()) {
            const qreal dpr = devicePixelRatioF();
            const QSize pixels(qCeil(width() * dpr), qCeil(height() * dpr));
            if (layerBuffer.size() != pixels || layerBuffer.devicePixelRatio() != dpr) {
                layerBuffer = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
                layerBuffer.setDevicePixelRatio(dpr);
            }
            layerBuffer.fill(Qt::transparent);
            {
                QPainter layers(&layerBuffer);
                paintScene(layers, &layerBuffer);
            }
            p.drawImage(QPoint(0, 0), layerBuffer);
            return;
        }
        p.fillRect(event->rect(), Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        paintScene(p, nullptr);
    }

    void paintScene(QPainter &p, const QImage *scene)
    {
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);

        const auto d = detailMotion.progress();
        if (d > 0) {
            const auto bounds = detailBox.united(detailShell(0).toAlignedRect()).adjusted(0, -3, 0, 3);
            detailBlur.paint(p, bounds, detailBlurReach(), [&](QPainter &panel) { paintDetail(panel, d); });
        }

        const auto main = primaryPane();
        const auto bounds = listBox.united(compactBox).adjusted(0, -3, 0, 3);
        primaryBlur.paint(p, bounds, main.motionBlur, [&](QPainter &panel) { paintPrimary(panel, main); });

        if (checklistReveal.motion.progress() > 0 && shownChecklist) {
            const auto pane = checklistReveal.pane(checklistBox, 20);
            paintRevealGlass(p, *scene, pane);
            p.save();
            p.setClipPath(roundedPath(pane.rect, pane.radius), Qt::IntersectClip);
            p.setOpacity(checklistReveal.contentOpacity());
            p.setTransform(fitComposition(checklistBox, pane.rect), true);
            paintChecklist(p, *shownChecklist);
            p.restore();
        }
        if (checklistHint.motion.progress() > 0)
            paintDetailHint(p, *scene, checklistHint, false);
        if (deleteHint.motion.progress() > 0)
            paintDetailHint(p, *scene, deleteHint, true);

        if (hasComposer()) {
            frostUnderlay(p, *scene, composerBox, 30, 1);
            paintComposer(p);
        }
        if (tipReveal.motion.progress() > 0) {
            const auto pane = tipReveal.pane(tipBounds, 20);
            paintRevealGlass(p, *scene, pane);
            if (tipReveal.motion.progress() < 1)
                paintMovingDescription(p, pane);
        }
    }

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::Enter)
            previewExit.stop();
        if (event->type() == QEvent::Leave && hoverPreview)
            previewExit.start(170);
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress)
            commitInteraction();
        if (event->type() == QEvent::WindowDeactivate && interacted && !minimized && editMode == None)
            QTimer::singleShot(0, this, [this] {
                if (!isActiveWindow() && !minimized && editMode == None && dismissDetailGrace.hasExpired())
                    minimize();
            });
        return QWidget::event(event);
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress)
            commitInteraction();
        if (event->type() == QEvent::Wheel) {
            if (descriptionTask >= 0 && (object == tipCover || object == tip || object == tip->viewport())) {
                auto *wheel = static_cast<QWheelEvent *>(event);
                auto *bar = tip->verticalScrollBar();
                const int pixels = wheel->pixelDelta().isNull()
                    ? qRound(wheel->angleDelta().y() * bar->singleStep() * QApplication::wheelScrollLines() / 120.0)
                    : wheel->pixelDelta().y();
                bar->setValue(bar->value() - pixels);
                hideDelay.stop();
                wheel->accept();
                return true;
            }
            if (auto *hit = dynamic_cast<Hit *>(object)) {
                auto *wheel = static_cast<QWheelEvent *>(event);
                if (scrollAt(hit->mapTo(this, wheel->position().toPoint()), *wheel))
                    return true;
            }
        }
        if (object == tipCover && descriptionTask >= 0) {
            if (event->type() == QEvent::Enter) {
                tipHovered = true;
                hideDelay.stop();
                hoverDelay.stop();
            }
            if (event->type() == QEvent::Leave) {
                tipHovered = false;
                hideDelay.start(descriptionLeaveDelay);
            }
        }
        if (object == compactHit && minimized && event->type() == QEvent::MouseButtonPress) {
            compactHover.stop();
            compactSnap.stop();
            compactStart = static_cast<QMouseEvent *>(event)->position().x();
            compactBase = value(compactMotion);
            compactDragged = false;
        }
        if (object == compactHit && minimized && event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->buttons().testFlag(Qt::LeftButton)) {
                const qreal distance = compactStart - mouse->position().x();
                if (qAbs(distance) > 8 || compactDragged) {
                    compactDragged = true;
                    scrollCompact(compactBase + distance / 36, true);
                }
            }
        }
        if (object == compactHit && minimized && event->type() == QEvent::MouseButtonRelease && compactDragged)
            scrollCompact(qRound(compactAim));
        return QWidget::eventFilter(object, event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (!scrollAt(event->position().toPoint(), *event))
            QWidget::wheelEvent(event);
    }

private:
    bool scrollAt(const QPoint &position, QWheelEvent &event)
    {
        const QPoint delta = event.pixelDelta().isNull() ? event.angleDelta() : event.pixelDelta();
        const int amount = qAbs(delta.x()) > qAbs(delta.y()) ? delta.x() : delta.y();
        if (minimized && compactBox.contains(position)) {
            compactHover.stop();
            if (!event.pixelDelta().isNull()) {
                scrollCompact(compactAim - amount / 36.0);
                compactSnap.start(140);
            } else if (amount) {
                compactSnap.stop();
                scrollCompact(qRound(compactAim) + (amount > 0 ? -1 : 1));
            } else if (event.phase() == Qt::ScrollEnd) {
                compactSnap.stop();
                scrollCompact(qRound(compactAim));
            }
            event.accept();
            return true;
        }
        if (!amount)
            return false;
        const int step = amount > 0 ? -1 : 1;
        if (minimized)
            return false;
        if (checklistCover->isVisible() && checklistCover->mask().contains(position - checklistCover->pos())) {
            checklistOffset = std::clamp(checklistOffset + step, 0,
                std::max(0, int(tasks[selected].checklist.size()) - visibleRows));
            rebuild();
        } else if (fitComposition(listBox, primaryPane().rect).mapRect(QRectF(listViewport)).contains(position)) {
            const int pixels = event.pixelDelta().isNull()
                ? qRound(amount * rowHeight / 120.0) : amount;
            listOffset = std::clamp(listOffset - pixels, 0, maxListOffset());
            rebuild();
        } else {
            return false;
        }
        event.accept();
        return true;
    }

    enum EditMode { None, Create, Rename, Description, AddSubtask, RenameSubtask };

    QList<Task> tasks;
    QString taskFile;
    int selected = -1;
    int listOffset = 0;
    int checklistOffset = 0;
    qreal compactAim = 0;
    int hoveredTask = -1;
    int suppressDescription = -1;
    int descriptionTask = -1;
    int hoveredSubtask = -1;
    int editedSubtask = -1;
    qreal compactBase = 0;
    qreal compactStart = 0;
    bool compactDragged = false;
    bool compactScrolled = false;
    bool interacted = false;
    bool hoverPreview = false;
    bool tipHovered = false;
    bool minimized = false;
    bool checklist = false;
    bool deleting = false;
    bool blur = false;
    const GlassMode glassMode;
    EditMode editMode = None;
    QList<Hit *> controls;
    QList<QPair<Hit *, QRect>> listHitboxes;
    QList<QPair<Hit *, QRect>> detailHitboxes;
    QList<QPair<Hit *, QRect>> checklistHitboxes;
    Hit *compactHit = nullptr;
    Hit *addHit = nullptr;
    Hit *hoveredRow = nullptr;
    QWidget *checklistCover = nullptr;
    QWidget *tipCover = nullptr;
    QGraphicsOpacityEffect *tipOpacity = nullptr;
    QRect tipBounds;
    QTextEdit *tip = nullptr;
    QLineEdit *titleEdit = nullptr;
    QTextEdit *descriptionEdit = nullptr;
    QTimer hoverDelay;
    QTimer hideDelay;
    QTimer compactHover;
    QTimer compactSnap;
    QTimer previewExit;
    QDeadlineTimer dismissDetailGrace;
    PanelSpring collapse;
    PanelSpring detailMotion{315};
    PanelSpring markPress{175};
    QVariantAnimation markMode;
    QVariantAnimation compactMotion;
    QVariantAnimation markPulse;
    QVariantAnimation addMotion;
    QVariantAnimation shiftMotion;
    GlassReveal checklistReveal{395, QRectF(checklistDot).center()};
    GlassReveal tipReveal{365};
    GlassReveal checklistHint{275, QRectF(checklistDot).center()};
    GlassReveal deleteHint{275, QRectF(deleteDot).center()};
    QHash<int, qreal> previousShifts;
    int shiftTarget = -1;
    std::optional<Task> shownChecklist;
    int shownChecklistOffset = 0;
    QString glassPath;
    QByteArray publishedPanes;
    QRegion inputMask;
    QImage layerBuffer;
    PanelMotionBlur primaryBlur;
    PanelMotionBlur detailBlur;

    int lastOffset(int count) const { return std::max(0, int(tasks.size()) - count); }
    int maxListOffset() const { return lastOffset(visibleRows) * rowHeight; }
    int firstVisibleTask() const { return listOffset / rowHeight; }
    int endVisibleTask() const
    {
        return std::min(int(tasks.size()), (listOffset + listViewport.height() + rowHeight - 1) / rowHeight);
    }
    int rowY(int index) const { return index * rowHeight - listOffset; }

    QRect tipBox() const
    {
        auto bounds = box(824, 163 + rowY(descriptionTask), 291, 221);
        if (bounds.bottom() > rect().bottom() - 4)
            bounds.moveBottom(rect().bottom() - 4);
        return bounds;
    }

    int subCount() const
    {
        return std::min(visibleRows, int(tasks[selected].checklist.size()) - checklistOffset);
    }

    GlassPane primaryPane() const
    {
        const qreal collapseAmount = collapse.progress();
        return {interpolate(listBox, compactBox, collapseAmount), 20 + 20 * collapseAmount, 1, 1.9 * collapse.motionBlur()};
    }

    qreal detailBlurReach() const { return 1.7 * detailMotion.motionBlur(); }

    static QPointF detailShift(qreal fraction)
    {
        return {0, -27 * (1 - fraction)};
    }

    static QRectF detailShell(qreal fraction)
    {
        const qreal closed = 1 - fraction;
        return QRectF(detailBox).adjusted(32 * closed, 0, -32 * closed, -29 * closed)
            .translated(detailShift(fraction));
    }

    QRectF pressedMark() const
    {
        const qreal inset = 4.5 * std::max(markPress.progress(), value(markPulse));
        return QRectF(markBox).adjusted(inset, inset, -inset, -inset);
    }

    static void scaled(QPainter &p, const QRectF &from, const QRectF &to, qreal opacity,
                       const std::function<void()> &paint)
    {
        p.save();
        p.setOpacity(opacity);
        p.translate(to.topLeft());
        p.scale(to.width() / from.width(), to.height() / from.height());
        p.translate(-from.topLeft());
        paint();
        p.restore();
    }

    void glass(QPainter &p, const QRectF &rect, qreal radius) const
    {
        const auto outline = roundedPath(rect.adjusted(.5, .5, -.5, -.5), radius);
        if (!glassPath.isEmpty()) {
            p.fillPath(outline, QColor(0, 0, 0, 13));
            return;
        }

        p.fillPath(outline, QColor(0, 0, 0, blur ? 25 : 210));

        QLinearGradient edge(rect.topLeft(), rect.bottomRight());
        edge.setColorAt(0, QColor(255, 255, 255, 115));
        edge.setColorAt(.40, QColor(255, 255, 255, 20));
        edge.setColorAt(.72, QColor(255, 255, 255, 6));
        edge.setColorAt(1, QColor(255, 255, 255, 96));
        p.strokePath(outline, QPen(edge, .8));
    }

    void paintRevealGlass(QPainter &p, const QImage &scene, const GlassPane &pane) const
    {
        frostUnderlay(p, scene, pane.rect, pane.radius, pane.opacity);
        p.save();
        p.setOpacity(pane.opacity);
        glass(p, pane.rect, pane.radius);
        p.restore();
    }

    void paintMovingDescription(QPainter &p, const GlassPane &pane) const
    {
        const auto opacity = tipReveal.contentOpacity();
        if (opacity == 0)
            return;
        const QRect viewport = tip->viewport()->geometry().translated(tipBounds.topLeft() + tip->pos());
        const QPoint scroll(tip->horizontalScrollBar()->value(), tip->verticalScrollBar()->value());
        QAbstractTextDocumentLayout::PaintContext context;
        context.palette = tip->palette();
        context.palette.setColor(QPalette::Text, Qt::white);
        context.clip = QRectF(scroll, viewport.size());
        p.save();
        p.setClipPath(roundedPath(pane.rect, pane.radius), Qt::IntersectClip);
        p.setOpacity(opacity);
        p.setTransform(fitComposition(tipBounds, pane.rect), true);
        p.setClipRect(viewport, Qt::IntersectClip);
        p.translate(viewport.topLeft() - scroll);
        tip->document()->documentLayout()->draw(&p, context);
        p.restore();
    }

    void paintList(QPainter &p) const
    {
        label(p, box(812, 82, 96, 31), QStringLiteral("Tasks"), heading("Medium", 40));

        p.save();
        p.setClipRect(listViewport);
        for (int index = firstVisibleTask(); index < endVisibleTask(); ++index) {
            const auto &task = tasks[index];
            const int percent = task.percent();
            const int y = rowY(index);
            const qreal shift = rowShift(index);
            const bool badge = task.now && percent < 100;
            const auto font = display(percent == 100 ? "Light" : "Medium", 24);
            const qreal titleX = 856 - 16 * shift;
            const QRectF area(titleX - originX, 139 + y - originY, badge ? 1089 - titleX : 249, 19);
            label(p, area, shortened(task.title, font, qFloor(area.width())), font,
                  percent == 100 ? QColor(255, 255, 255, 204) : QColor(Qt::white));
            if (badge) {
                asset(p, "now-badge", 1092, 139 + y, 35.625, 19);
                label(p, box(1099, 143 + y, 21, 12), QStringLiteral("RN"), display("Regular", 12), Qt::black, true);
            }
            if (index + 1 < tasks.size())
                asset(p, "divider", 840, 171 + y + (index == 0 ? 0 : 2), 291, 1);
        }
        p.restore();

        const auto a = value(addMotion);
        if (a > 0) {
            const auto target = interpolate(addDot, addCircle, a);
            const auto opacity = p.opacity();
            scaled(p, addCircle, target, opacity, [&p, a] {
                asset(p, "add-circle", 1082, 67, 62, 62);
                p.setOpacity(p.opacity() * qBound(0.0, (a - .22) / .55, 1.0));
                asset(p, "add-vertical", 1116, 82, 32, 5, 90);
                asset(p, "add-horizontal", 1129, 101, 32, 5, 180);
            });
        } else {
            asset(p, "green-dot", 1102, 75, 14, 14);
        }
        if (a < .55) {
            p.save();
            p.setOpacity(p.opacity() * (1 - a / .55));
            asset(p, "yellow-dot", 1121, 75, 14, 14);
            p.restore();
        }
    }

    void paintPrimary(QPainter &p, const GlassPane &pane) const
    {
        const auto f = collapse.progress();
        glass(p, pane.rect, pane.radius);
        p.save();
        p.setClipPath(roundedPath(pane.rect, pane.radius));
        const auto listOpacity = 1 - fade(.04, .64, f);
        if (listOpacity > 0) {
            p.save();
            p.setOpacity(listOpacity);
            p.setTransform(fitComposition(listBox, pane.rect), true);
            paintList(p);
            p.restore();
        }
        paintStatusDots(p, f);
        if (f > .54) {
            p.save();
            p.setOpacity(fade(.54, .94, f));
            const qreal size = std::lerp(.76, 1., fade(.54, 1, f));
            const auto center = QRectF(compactBox).center();
            p.translate(center);
            p.scale(size, size);
            p.translate(-center);
            paintCompactCount(p);
            p.restore();
        }
        p.restore();
    }

    void paintDetail(QPainter &p, qreal fraction) const
    {
        const auto shell = detailShell(fraction);
        const auto contentOpacity = fade(.10, .82, fraction);
        const auto mode = value(markMode);
        p.save();
        p.setOpacity(fade(0, .72, fraction));
        glass(p, shell, 30);
        p.setClipPath(roundedPath(shell, 30), Qt::IntersectClip);
        p.setOpacity(contentOpacity);
        p.setTransform(fitComposition(detailBox, shell), true);
        glass(p, progressBox, 19);
        const auto titleFont = heading("SemiBold", 24);
        const auto title = QRectF(box(826, 373, 148, 17));
        if (mode < 1) {
            const auto hint = std::max(checklistHint.contentOpacity(), deleteHint.contentOpacity());
            p.setOpacity(contentOpacity * (1 - mode) * (1 - hint));
            label(p, title.translated(0, -5 * mode), QStringLiteral("Task Detail"), titleFont);
        }
        if (mode > 0) {
            p.setOpacity(contentOpacity * mode);
            const auto confirmation = QStringLiteral("Confirm Delete");
            auto confirmationFont = titleFont;
            const qreal advance = QFontMetricsF(titleFont).horizontalAdvance(confirmation);
            if (advance > title.width())
                confirmationFont.setPixelSize(qFloor(titleFont.pixelSize() * title.width() / advance));
            label(p, title.translated(0, 5 * (1 - mode)), confirmation, confirmationFont);
        }
        p.setOpacity(contentOpacity);
        label(p, box(871, 408, 113, 15), QStringLiteral("Progress"), display("Light", 18), Qt::white, true);
        asset(p, "green-dot", 979, 373, 14, 14);
        asset(p, "yellow-dot", 998, 373, 14, 14);
        asset(p, "red-dot", 1017, 373, 14, 14);
        const auto tint = QColor::fromRgbF(std::lerp(green.redF(), red.redF(), mode),
            std::lerp(green.greenF(), red.greenF(), mode), std::lerp(green.blueF(), red.blueF(), mode),
            std::lerp(green.alphaF(), red.alphaF(), mode));
        scaled(p, markBox, pressedMark(), contentOpacity, [&p, tint, mode] {
            p.fillPath(roundedPath(markBox, 36), tint);
            paintMark(p, mode);
        });
        p.restore();
    }

    static void paintMark(QPainter &p, qreal amount)
    {
        // The prototype matches these two diagonal strokes by layer and eases both endpoints.
        static const QLineF check[] = {{26.4645, 49, 18, 40.5355}, {27, 49.4645, 50.4645, 26}};
        static const QLineF cross[] = {{49.6985, 48.663, 23.53554, 22}, {23, 48.663, 49.1629, 22}};
        QPainterPath path;
        for (int stroke = 0; stroke < 2; ++stroke) {
            const auto start = check[stroke].p1() + (cross[stroke].p1() - check[stroke].p1()) * amount;
            const auto end = check[stroke].p2() + (cross[stroke].p2() - check[stroke].p2()) * amount;
            path.moveTo(markBox.topLeft() + start);
            path.lineTo(markBox.topLeft() + end);
        }
        p.strokePath(path, QPen(Qt::white, 5, Qt::SolidLine, Qt::RoundCap));
    }

    GlassPane detailHintPane(const GlassReveal &hint) const
    {
        const auto detail = detailMotion.progress();
        const auto composition = fitComposition(detailBox, detailShell(detail));
        auto pane = hint.pane(composition.mapRect(QRectF(detailHintBox)), 14 * composition.m11());
        pane.opacity *= fade(.64, .96, detail) * (1 - value(markMode));
        return pane;
    }

    void paintDetailHint(QPainter &p, const QImage &scene, const GlassReveal &hint, bool trash) const
    {
        const auto pane = detailHintPane(hint);
        if (pane.opacity <= 0)
            return;
        paintRevealGlass(p, scene, pane);
        p.save();
        p.setClipPath(roundedPath(pane.rect, pane.radius), Qt::IntersectClip);
        p.setOpacity(hint.contentOpacity() * pane.opacity);
        p.setTransform(fitComposition(detailHintBox, pane.rect), true);
        if (trash)
            asset(p, "trash", 831, 373, 13, 14);
        const auto checklistText = checklist ? QStringLiteral("Close Checklist") : QStringLiteral("Task Checklist");
        label(p, trash ? box(853, 367, 105, 26) : box(829, 367, 133, 26),
              trash ? QStringLiteral("Delete Task") : checklistText, display("Medium", 16), Qt::white, true);
        p.restore();
    }

    void paintChecklist(QPainter &p, const Task &displayTask) const
    {
        label(p, box(684, 302, 260, 29), QStringLiteral("Task Checklist"), heading("Medium", 40));
        label(p, box(697, 332, 103, 14), QStringLiteral("Edit description →"), display("Light", 12),
              QColor(255, 255, 255, 204));

        const int count = std::min(visibleRows, int(displayTask.checklist.size()) - shownChecklistOffset);
        for (int row = 0; row < count; ++row) {
            const int index = shownChecklistOffset + row;
            const auto &item = displayTask.checklist[index];
            const int y = row * 40;
            const bool hot = hoveredSubtask == index;
            if (hot)
                p.fillPath(roundedPath(box(684, 355 + y, 264, 36), 18), QColor(255, 255, 255, 38));
            asset(p, item.done ? "sub-done" : "sub-open", 694, 363 + y, 20, 20);
            if (item.done)
                asset(p, "sub-check", 697, 368 + y, 13.6667, 10.5);
            if (editMode != RenameSubtask || editedSubtask != index) {
                const auto font = display("Regular", 24);
                label(p, box(721, 363 + y, 217, 20), shortened(item.title, font, hot ? 156 : 217), font);
            }
            if (hot && editMode == None) {
                asset(p, "pencil", 887.7, 363.7 + y, 17.7156, 17.7907);
                asset(p, "trash", 917.2, 363.7 + y, 17.6671, 18.8);
            }
        }

        if (editMode != AddSubtask) {
            asset(p, "sub-add", 901, 472, 54, 54);
            asset(p, "sub-add-vertical", 925, 516, 34, 5, -90);
            asset(p, "sub-add-horizontal", 911, 497, 34, 5);
        }
    }

    QPointF compactDot(int index) const
    {
        const qreal slot = index - value(compactMotion);
        return {893 + slot * 36 - std::max(0.0, 1 - qAbs(slot - 1)), 66};
    }

    QRectF statusBounds(int index, bool inList, bool inCompact, qreal fraction) const
    {
        const QPointF origin(originX, originY);
        const QRectF compact(compactDot(index) - origin, QSizeF(24, 24));
        if (!inList)
            return compact.translated(0, 10 * (1 - fraction));
        const QRectF full(QPointF(818 - 11 * rowShift(index), 136 + rowY(index)) - origin, QSizeF(24, 24));
        const auto expanded = fitComposition(listBox, primaryPane().rect).mapRect(full);
        if (!inCompact)
            return expanded;
        return interpolate(expanded, compact, fade(.12, .94, fraction));
    }

    QRectF statusViewport(qreal fraction) const
    {
        const auto expanded = fitComposition(listBox, primaryPane().rect).mapRect(QRectF(listViewport));
        return interpolate(expanded, compactDotsBox, fade(.12, .94, fraction));
    }

    void paintExpandedDot(QPainter &p, const Task &task, QPointF dot) const
    {
        const int percent = task.percent();
        asset(p, percent == 100 ? "ring-complete" : "ring-open", dot.x(), dot.y(), 24, 24);
        if (percent > 0 && percent < 100 && !task.now) {
            p.setPen(QPen(QColor(0x17, 0xd5, 0x36), 5, Qt::SolidLine, Qt::FlatCap));
            p.drawArc(QRectF(dot - QPointF(originX - 2, originY - 2), QSizeF(20, 20)),
                      90 * 16, -qRound(360 * 16 * percent / 100.0));
        }
    }

    void paintCompactDot(QPainter &p, const Task &task, QPointF dot) const
    {
        const int percent = task.percent();
        asset(p, percent == 100 ? "compact-complete" : "compact-open", dot.x(), dot.y(), 24, 24);
        const QRectF circle(dot - QPointF(originX, originY), QSizeF(24, 24));
        if (percent == 25) {
            asset(p, "compact-progress", dot.x(), dot.y() + .7232, 24, 23.2768);
        } else if (percent > 0 && percent < 100) {
            p.setPen(Qt::NoPen);
            p.setBrush(orange);
            p.drawPie(circle, 90 * 16, -qRound(360 * 16 * percent / 100.0));
        }
        if (glassPath.isEmpty()) {
            QLinearGradient rim(circle.topLeft(), circle.bottomRight());
            rim.setColorAt(0, QColor(255, 255, 255, 102));
            rim.setColorAt(.52, QColor(255, 255, 255, 12));
            rim.setColorAt(1, QColor(255, 255, 255, 81));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(rim, .8));
            p.drawEllipse(circle.adjusted(.4, .4, -.4, -.4));
        }
    }

    int firstCompactTask() const { return qFloor(value(compactMotion)); }
    int endCompactTask() const { return std::min(int(tasks.size()), qCeil(value(compactMotion) + 3)); }

    void paintStatusDots(QPainter &p, qreal fraction) const
    {
        const int first = firstVisibleTask();
        const int end = endVisibleTask();
        const int compactFirst = firstCompactTask();
        const int compactEnd = endCompactTask();
        p.save();
        p.setClipRect(statusViewport(fraction), Qt::IntersectClip);
        const auto drawDot = [&](int index, bool inList, bool inCompact) {
            const auto bounds = statusBounds(index, inList, inCompact, fraction);
            const qreal dotFill = fade(.24, .82, fraction);
            const qreal ring = inCompact ? 1 - dotFill : 1 - fade(.06, .56, fraction);
            const auto position = bounds.topLeft() + QPointF(originX, originY);
            scaled(p, QRectF(bounds.topLeft(), QSizeF(24, 24)), bounds, 1, [&] {
                if (inList && ring > 0) {
                    p.setOpacity(ring);
                    paintExpandedDot(p, tasks[index], position);
                }
                if (inCompact && dotFill > 0) {
                    p.setOpacity(dotFill);
                    paintCompactDot(p, tasks[index], position);
                }
            });
        };
        for (int i = first; i < end; ++i)
            drawDot(i, true, i >= compactFirst && i < compactEnd);
        for (int i = compactFirst; i < compactEnd; ++i)
            if (i < first || i >= end)
                drawDot(i, false, true);
        p.restore();
    }

    void paintCompactCount(QPainter &p) const
    {
        const int remaining = int(tasks.size()) - qRound(value(compactMotion)) - 3;
        if (remaining > 0) {
            auto font = display("Light", 32);
            font.setLetterSpacing(QFont::AbsoluteSpacing, -1.6);
            label(p, box(1008, 72, 48, 13), QStringLiteral("+%1").arg(remaining), font);
        }
    }

    void paintComposer(QPainter &p) const
    {
        glass(p, composerBox, 30);
        const QString name = editMode == Create ? QStringLiteral("Add Task")
            : editMode == Rename ? QStringLiteral("Edit Task") : QStringLiteral("Edit Description");
        label(p, box(826, 373, 274, 24), name, heading("SemiBold", 24));
        asset(p, "yellow-dot", 1097, 378, 14, 14);
        p.fillPath(roundedPath(box(1073, 490, 40, 40), 20), green);
        asset(p, "complete-mark", 1082, 501, 23.2, 17.8);
    }

    Hit *button(QRect bounds, const QString &name, std::function<void()> action, QWidget *parent = nullptr)
    {
        auto *hit = new Hit(parent ? parent : this);
        hit->installEventFilter(this);
        hit->setGeometry(parent ? bounds.translated(-parent->pos()) : bounds);
        hit->setAccessibleName(name);
        hit->show();
        connect(hit, &QAbstractButton::clicked, this, [this, action = std::move(action)] {
            commitInteraction();
            action();
        });
        controls.append(hit);
        return hit;
    }

    void clearButtons()
    {
        for (auto *hit : std::as_const(controls)) {
            hit->hover = {};
            hit->hide();
            hit->deleteLater();
        }
        controls.clear();
        listHitboxes.clear();
        detailHitboxes.clear();
        checklistHitboxes.clear();
        addHit = nullptr;
        compactHit = nullptr;
    }

    bool hasDetail() const { return !minimized && selected >= 0 && editMode == None; }
    bool hasComposer() const { return editMode == Create || editMode == Rename || editMode == Description; }
    bool hasChecklist() const { return !minimized && checklist && selected >= 0 && !hasComposer(); }

    qreal rowShift(int index) const
    {
        const qreal f = value(shiftMotion);
        return previousShifts.value(index) * (1 - f) + (shiftTarget == index ? f : 0);
    }

    void retargetSelection()
    {
        if (shiftTarget == selected)
            return;
        QHash<int, qreal> saved;
        for (auto it = previousShifts.cbegin(); it != previousShifts.cend(); ++it) {
            const qreal shift = rowShift(it.key());
            if (shift > .001)
                saved.insert(it.key(), shift);
        }
        if (shiftTarget >= 0)
            saved.insert(shiftTarget, rowShift(shiftTarget));
        previousShifts = std::move(saved);
        shiftTarget = selected;
        shiftMotion.stop();
        {
            const QSignalBlocker block(&shiftMotion);
            shiftMotion.setDuration(225);
            shiftMotion.setStartValue(0.0);
            shiftMotion.setEndValue(1.0);
            shiftMotion.setCurrentTime(0);
        }
        shiftMotion.start();
    }

    void rebuild()
    {
        closeDescription();
        hoverDelay.stop();
        compactHover.stop();
        hoveredTask = -1;
        hoveredRow = nullptr;
        hoveredSubtask = -1;
        clearButtons();
        checklistCover->hide();
        checklistHint.motion.retarget(0);
        deleteHint.motion.retarget(0);
        animateTo(addMotion, 0, 220);
        retargetSelection();
        collapse.retarget(minimized ? 1 : 0);
        if (hasDetail()) {
            if (detailMotion.progress() == 0)
                place(markMode, deleting ? 1 : 0);
            else
                animateTo(markMode, deleting ? 1 : 0, 300);
        }
        detailMotion.retarget(hasDetail() ? 1 : 0);
        if (hasChecklist()) {
            shownChecklist = tasks[selected];
            shownChecklistOffset = checklistOffset;
        }
        checklistReveal.motion.retarget(hasChecklist() ? 1 : 0);

        if (minimized) {
            compactHit = button(compactBox, QStringLiteral("Restore task list"), [this] {
                if (!compactDragged)
                    restore();
                compactDragged = false;
            });
            compactHit->hover = [this](bool inside) {
                if (inside && !compactDragged)
                    compactHover.start(360);
                else
                    compactHover.stop();
            };
        } else {
            const bool composer = hasComposer();
            if (!composer)
                listButtons();

            if (hasDetail())
                detailButtons();
            if (hasChecklist()) {
                checklistCover->raise();
                checklistButtons();
            }
            if (composer) {
                button(box(1092, 373, 24, 24), QStringLiteral("Cancel editing"), [this] { cancelEdit(); });
                button(box(1073, 490, 40, 40), QStringLiteral("Save task"), [this] { finishEdit(); });
            }
        }

        refreshFrame();
    }

    void listButtons()
    {
        for (int index = firstVisibleTask(); index < endVisibleTask(); ++index) {
            const auto &task = tasks[index];
            const auto bounds = box(801, 123 + rowY(index), 329, 48).intersected(listViewport);
            if (bounds.isEmpty())
                continue;
            auto *hit = button(bounds,
                QStringLiteral("%1, %2% complete").arg(task.title).arg(task.percent()), [this, index] {
                    selected = index;
                    suppressDescription = index;
                    deleting = false;
                    checklist = false;
                    checklistOffset = 0;
                    cancelEdit();
                });
            listHitboxes.append({hit, bounds});
            hit->setMouseTracking(true);
            hit->hover = [this, index, hit](bool entered) {
                if (!entered) {
                    if (suppressDescription == index)
                        suppressDescription = -1;
                    if (hoveredTask == index) {
                        hoveredTask = -1;
                        hoveredRow = nullptr;
                        hoverDelay.stop();
                    }
                    if (descriptionTask >= 0 && !tipHovered)
                        hideDelay.start(descriptionLeaveDelay);
                    return;
                }
                hoveredTask = index;
                hoveredRow = hit;
                if (descriptionTask == index) {
                    hideDelay.stop();
                    return;
                }
                if (descriptionTask >= 0 && !tipHovered && !hideDelay.isActive())
                    hideDelay.start(descriptionLeaveDelay);
                if (suppressDescription != index && !tipHovered && editMode == None && !tasks[index].description.isEmpty())
                    hoverDelay.start(750);
            };
        }

        addHit = button(addDot.adjusted(-2, -4, 2, 4), QStringLiteral("Add task"),
                        [this] { beginEdit(Create); });
        addHit->hover = [this](bool entered) {
            animateTo(addMotion, entered ? 1 : 0, entered ? 260 : 210);
            refreshFrame();
        };
        const auto minimizeBox = box(1119, 70, 23, 24);
        auto *minimizeHit = button(minimizeBox, QStringLiteral("Minimize"), [this] { minimize(); });
        listHitboxes.append({minimizeHit, minimizeBox});
    }

    void detailButtons()
    {
        const auto detailButton = [this](QRect rect, const QString &name, std::function<void()> action) {
            auto *hit = button(rect, name, std::move(action));
            detailHitboxes.append({hit, rect});
            return hit;
        };
        auto *greenControl = detailButton(box(972, 368, 23, 24), QStringLiteral("Open task checklist"), [this] {
            checklist = !checklist;
            checklistOffset = 0;
            deleting = false;
            rebuild();
        });
        connect(greenControl, &QAbstractButton::pressed, this, [this, greenControl] {
            if (!checklist && checklistReveal.motion.progress() == 0)
                checklistReveal.origin = greenControl->pointerIn(this);
        });
        greenControl->hover = [this](bool inside) { setDetailHint(checklistHint, deleteHint, checklistDot, inside); };
        detailButton(box(995, 368, 19, 24), QStringLiteral("Close task detail"), [this] {
            // Removing the panel can put the pointer back over another application.
            dismissDetailGrace.setRemainingTime(330);
            selected = -1;
            checklist = deleting = false;
            rebuild();
        });
        auto *redControl = detailButton(box(1014, 368, 21, 24), QStringLiteral("Delete task"), [this] {
            deleting = !deleting;
            checklist = false;
            rebuild();
        });
        redControl->hover = [this](bool inside) { setDetailHint(deleteHint, checklistHint, deleteDot, inside); };
        auto *primary = detailButton(markBox, deleting ? QStringLiteral("Confirm delete task") : QStringLiteral("Mark as 100% complete"), [this] {
            if (markPulse.state() != QAbstractAnimation::Running)
                markPulse.start();
            if (deleting) {
                if (changeTasks([this] { tasks.removeAt(selected); })) {
                    selected = -1;
                    listOffset = std::min(listOffset, maxListOffset());
                    deleting = false;
                }
            } else {
                changeTasks([this] { tasks[selected].markComplete(); });
            }
            rebuild();
        });
        connect(primary, &QAbstractButton::pressed, this, [this] { markPress.retarget(1); });
        connect(primary, &QAbstractButton::released, this, [this] { markPress.retarget(0); });
        detailButton(progressBox, QStringLiteral("Progress, %1% complete. Set current task.").arg(tasks[selected].percent()), [this] {
            if (tasks[selected].percent() == 100)
                return;
            const bool now = !tasks[selected].now;
            changeTasks([this, now] {
                for (auto &task : tasks)
                    task.now = false;
                tasks[selected].now = now;
            });
            rebuild();
        });
    }

    void setDetailHint(GlassReveal &hint, GlassReveal &other, const QRect &dot, bool inside)
    {
        const bool show = inside && hasDetail() && !deleting;
        if (show) {
            other.motion.retarget(0);
            if (hint.motion.progress() == 0)
                hint.origin = fitComposition(detailBox, detailShell(detailMotion.progress())).map(QRectF(dot).center());
        }
        hint.motion.retarget(show ? 1 : 0);
    }

    void checklistButtons()
    {
        const auto checklistButton = [this](QRect bounds, const QString &name, std::function<void()> action) {
            auto *hit = button(bounds, name, std::move(action), checklistCover);
            checklistHitboxes.append({hit, bounds});
            return hit;
        };
        checklistButton(box(693, 331, 115, 17), QStringLiteral("Edit description"), [this] { beginEdit(Description); });
        for (int row = 0; row < subCount(); ++row) {
            const int index = checklistOffset + row;
            const int y = row * 40;
            const auto &item = tasks[selected].checklist[index];
            const bool done = item.done;
            auto *toggle = checklistButton(box(684, 355 + y, 198, 36), item.title, [this, index, done] {
                changeTasks([this, index, done] { tasks[selected].checklist[index].done = !done; });
                rebuild();
            });
            toggle->setCheckable(true);
            toggle->setChecked(done);

            auto *edit = checklistButton(box(882, 355 + y, 31, 36), QStringLiteral("Edit %1").arg(item.title), [this, index] {
                editedSubtask = index;
                beginEdit(RenameSubtask);
            });
            auto *remove = checklistButton(box(913, 355 + y, 34, 36), QStringLiteral("Delete %1").arg(item.title), [this, index] {
                if (changeTasks([this, index] { tasks[selected].checklist.removeAt(index); }))
                    checklistOffset = std::min(checklistOffset, std::max(0, int(tasks[selected].checklist.size()) - visibleRows));
                rebuild();
            });

            for (auto *hit : {toggle, edit, remove}) {
                hit->hover = [this, index](bool entered) {
                    if (entered || hoveredSubtask == index)
                        hoveredSubtask = entered ? index : -1;
                    update();
                };
            }
        }
        checklistButton(checklistAdd, QStringLiteral("Add checklist item"), [this] { beginEdit(AddSubtask); });
    }

    QList<GlassPane> panes() const
    {
        QList<GlassPane> result;
        const qreal d = detailMotion.progress();
        if (d > 0) {
            const auto shell = detailShell(d);
            const auto composition = fitComposition(detailBox, shell);
            const auto oval = composition.mapRect(QRectF(progressBox));
            const auto mark = composition.mapRect(pressedMark());
            const auto contentOpacity = fade(.10, .82, d);
            const auto reach = detailBlurReach();
            result.append({shell, 30, fade(0, .72, d), reach});
            if (shell.contains(oval) && contentOpacity > 0)
                result.append({oval, 20 * composition.m11(), contentOpacity, reach});
            if (shell.contains(mark) && contentOpacity > 0)
                result.append({mark, mark.width() / 2, contentOpacity, reach});
        }
        const auto primary = primaryPane();
        result.append(primary);
        const qreal expanded = collapse.progress();
        const qreal a = value(addMotion);
        if (expanded < .1) {
            const auto composition = fitComposition(listBox, primary.rect);
            const auto add = composition.mapRect(interpolate(addDot, addCircle, a));
            result.append({add, add.width() / 2, 1 - expanded * 10, primary.motionBlur});
            if (a < .55)
                result.append({composition.mapRect(QRectF(box(1121, 75, 14, 14))), 7 * composition.m11(),
                               (1 - a / .55) * (1 - expanded * 10), primary.motionBlur});
        }
        if (expanded > .72 && !glassPath.isEmpty()) {
            const auto clip = statusViewport(expanded);
            for (int index = firstCompactTask(); index < endCompactTask(); ++index) {
                const auto circle = statusBounds(index, index >= firstVisibleTask() && index < endVisibleTask(), true, expanded);
                if (clip.adjusted(-.1, -.1, .1, .1).contains(circle))
                    result.append({circle, circle.width() / 2, fade(.72, .95, expanded), primary.motionBlur});
            }
        }
        const qreal c = checklistReveal.motion.progress();
        if (c > 0) {
            const auto pane = checklistReveal.pane(checklistBox, 20);
            result.append(pane);
            const auto add = fitComposition(checklistBox, pane.rect).mapRect(QRectF(checklistAdd));
            if (editMode != AddSubtask && checklistReveal.contentOpacity() > 0 && roundedPath(pane.rect, pane.radius).contains(add))
                result.append({add, add.width() / 2, checklistReveal.contentOpacity(), pane.motionBlur});
        }
        for (const auto *hint : {&checklistHint, &deleteHint}) {
            const auto pane = detailHintPane(*hint);
            if (pane.opacity > 0)
                result.append(pane);
        }
        if (hasComposer())
            result.append({composerBox, 30});
        if (tipReveal.motion.progress() > 0)
            result.append(tipReveal.pane(tipBounds, 20));
        return result;
    }

    void publishPanes(const QList<GlassPane> &visible)
    {
        QJsonArray records;
        for (const auto &pane : visible) {
            QJsonArray row{pane.rect.x(), pane.rect.y(), pane.rect.width(), pane.rect.height(), pane.radius, pane.opacity};
            if (glassMode == GlassMode::Motion && pane.motionBlur > 0)
                row.append(pane.motionBlur);
            records.append(row);
        }
        const auto payload = QJsonDocument(records).toJson(QJsonDocument::Compact);
        if (payload == publishedPanes)
            return;
        QSaveFile file(glassPath);
        if (file.open(QIODevice::WriteOnly) && file.write(payload) == payload.size() && file.commit())
            publishedPanes = payload;
    }

    static QRegion paneRegion(const GlassPane &pane)
    {
        return QRegion(roundedPath(pane.rect, pane.radius).toFillPolygon().toPolygon());
    }

    static void clipCover(QWidget *cover, const GlassPane &pane, bool visible)
    {
        if (!visible || pane.opacity <= 0) {
            cover->hide();
            return;
        }
        const auto exposed = paneRegion(pane) & cover->geometry();
        if (exposed.isEmpty()) {
            cover->hide();
            return;
        }
        const auto mask = exposed.translated(-cover->pos());
        if (mask != cover->mask())
            cover->setMask(mask);
        cover->show();
    }

    void shape()
    {
        if (auto *native = windowHandle()) {
            const auto visible = panes();
            QRegion region;
            for (const auto &pane : visible)
                region |= paneRegion(pane);
            region &= rect();
            if (region != inputMask) {
                inputMask = region;
                // The native mask limits input. The backing store still clears the old shape.
                native->setMask(region);
            }
            if (!glassPath.isEmpty()) {
                publishPanes(visible);
                return;
            }
            KWindowEffects::enableBlurBehind(native, true, region);
            const bool available = KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);
            if (blur != available) {
                blur = available;
                update();
            }
        }
    }

    void refreshFrame()
    {
        const auto main = fitComposition(listBox, primaryPane().rect);
        for (const auto &[hit, bounds] : listHitboxes)
            hit->setGeometry(main.mapRect(QRectF(bounds)).toRect());
        if (addHit) {
            const auto bounds = addMotion.endValue().toReal() > 0 ? addCircle : addDot.adjusted(-2, -4, 2, 4);
            addHit->setGeometry(main.mapRect(QRectF(bounds)).toRect());
        }
        const auto detail = fitComposition(detailBox, detailShell(detailMotion.progress()));
        for (const auto &[hit, bounds] : detailHitboxes)
            hit->setGeometry(detail.mapRect(QRectF(bounds)).toRect());
        const auto checklistPane = checklistReveal.pane(checklistBox, 20);
        const auto checklistLayout = fitComposition(checklistBox, checklistPane.rect);
        for (const auto &[hit, bounds] : checklistHitboxes)
            hit->setGeometry(checklistLayout.mapRect(QRectF(bounds)).toRect().translated(-checklistCover->pos()));
        clipCover(checklistCover, checklistPane, hasChecklist());
        clipCover(tipCover, tipReveal.pane(tipBounds, 20), tipReveal.motion.progress() > 0);
        tipOpacity->setOpacity(tipReveal.motion.progress() == 1 ? 1 : 0);
        shape();
        update();
    }

    void showDescription()
    {
        if (!hoveredRow || tipHovered || editMode != None || minimized)
            return;
        tipReveal.origin = hoveredRow->pointerIn(this);
        descriptionTask = hoveredTask;
        tip->document()->setDefaultFont(display("Regular", 18));
        tip->document()->setDefaultStyleSheet(QStringLiteral("body { color: white; }"));
        tip->document()->setDocumentMargin(0);
        tip->setMarkdown(tasks[descriptionTask].description);
        tip->verticalScrollBar()->setValue(0);
        tipBounds = tipBox();
        tipCover->setGeometry(tipBounds);
        tip->setGeometry(tipCover->rect().adjusted(22, 11, -22, -18));
        tipCover->setAttribute(Qt::WA_TransparentForMouseEvents, false);
        tip->show();
        tipCover->raise();
        tipReveal.motion.retarget(1);
        refreshFrame();
    }

    void closeDescription()
    {
        hideDelay.stop();
        if (descriptionTask < 0)
            return;
        descriptionTask = -1;
        tipHovered = false;
        tipCover->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        tipReveal.motion.retarget(0);
        refreshFrame();
    }

    void minimize()
    {
        if (minimized || editMode != None)
            return;
        hoverPreview = false;
        previewExit.stop();
        minimized = true;
        checklist = deleting = false;
        if (collapse.progress() == 0) {
            compactScrolled = false;
            compactAim = std::min(firstVisibleTask(), lastOffset(3));
            place(compactMotion, compactAim);
        }
        rebuild();
    }

    void commitInteraction()
    {
        interacted = true;
        hoverPreview = false;
        previewExit.stop();
    }

    void restore(bool temporary = false)
    {
        if (!temporary) {
            hoverPreview = false;
            previewExit.stop();
        }
        if (!minimized)
            return;
        hoverPreview = temporary;
        minimized = false;
        compactSnap.stop();
        if (compactScrolled)
            listOffset = std::min(qRound(compactAim) * rowHeight, maxListOffset());
        rebuild();
    }

    void scrollCompact(qreal target, bool immediate = false)
    {
        target = std::clamp(target, 0.0, qreal(lastOffset(3)));
        if (target != compactAim)
            compactScrolled = true;
        compactAim = target;
        if (immediate) {
            place(compactMotion, target);
            refreshFrame();
        } else {
            animateTo(compactMotion, target, 185);
        }
    }

    bool changeTasks(const std::function<void()> &change)
    {
        const auto before = tasks;
        change();
        if (saveTasks(taskFile, tasks))
            return true;

        tasks = before;
        QMessageBox::warning(this, QStringLiteral("Task Tracker"), QStringLiteral("The task file could not be saved."));
        return false;
    }

    void beginEdit(EditMode mode)
    {
        if (editMode != None)
            return;
        editMode = mode;
        deleting = false;
        rebuild();

        const auto fieldStyle = QStringLiteral(
            "color: white; background: rgba(0,0,0,90); border: 1px solid rgba(255,255,255,72);"
            "border-radius: 10px; padding: 4px 8px; selection-background-color: #26783a;");
        if (mode != Description) {
            titleEdit = new QLineEdit(this);
            titleEdit->setFont(display("Regular", 18));
            titleEdit->setStyleSheet(fieldStyle);
            titleEdit->setAccessibleName(QStringLiteral("Title"));
            const bool sub = mode == AddSubtask || mode == RenameSubtask;
            titleEdit->setPlaceholderText(sub ? QStringLiteral("Subtask") : QStringLiteral("Task name"));
            titleEdit->setGeometry(mode == AddSubtask ? box(686, 496, 263, 32)
                : mode == RenameSubtask ? box(719, 356 + (editedSubtask - checklistOffset) * 40, 224, 32)
                : box(824, 405, 291, 32));
            if (mode == Rename)
                titleEdit->setText(tasks[selected].title);
            if (mode == RenameSubtask)
                titleEdit->setText(tasks[selected].checklist[editedSubtask].title);
            titleEdit->selectAll();
            titleEdit->show();
            connect(titleEdit, &QLineEdit::returnPressed, this, [this] { finishEdit(); });
        }

        if (mode == Create || mode == Description) {
            descriptionEdit = new QTextEdit(this);
            descriptionEdit->setFont(display("Regular", 17));
            descriptionEdit->setStyleSheet(fieldStyle);
            descriptionEdit->setAcceptRichText(false);
            descriptionEdit->setAccessibleName(QStringLiteral("Markdown description"));
            descriptionEdit->setPlaceholderText(QStringLiteral("Description"));
            descriptionEdit->setGeometry(mode == Create ? box(824, 443, 291, 42) : box(824, 404, 291, 81));
            if (mode == Description)
                descriptionEdit->setPlainText(tasks[selected].description);
            descriptionEdit->show();
            auto *save = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), descriptionEdit);
            connect(save, &QShortcut::activated, this, [this] { finishEdit(); });
        }

        if (titleEdit)
            titleEdit->setFocus();
        else
            descriptionEdit->setFocus();
    }

    void cancelEdit()
    {
        for (auto *field : {static_cast<QWidget *>(titleEdit), static_cast<QWidget *>(descriptionEdit)}) {
            if (field) {
                field->hide();
                field->deleteLater();
            }
        }
        titleEdit = nullptr;
        descriptionEdit = nullptr;
        editMode = None;
        rebuild();
    }

    void finishEdit()
    {
        if (editMode == None)
            return;
        const QString title = titleEdit ? titleEdit->text().trimmed() : QString();
        const QString description = descriptionEdit ? descriptionEdit->toPlainText().trimmed() : QString();
        if (titleEdit && title.isEmpty()) {
            titleEdit->setFocus();
            return;
        }

        const auto mode = editMode;
        if (!changeTasks([&] {
            if (mode == Create)
                tasks.append({title, description, 0, false, {}});
            else if (mode == Rename)
                tasks[selected].title = title;
            else if (mode == Description)
                tasks[selected].description = description;
            else if (mode == AddSubtask)
                tasks[selected].checklist.append({title, false});
            else
                tasks[selected].checklist[editedSubtask].title = title;
        }))
            return;

        if (mode == Create) {
            listOffset = maxListOffset();
            checklist = false;
        }
        if (mode == AddSubtask)
            checklistOffset = std::max(0, int(tasks[selected].checklist.size()) - visibleRows);
        cancelEdit();
    }
};

const auto activationPath = QStringLiteral("/Tracker");
const auto activationInterface = QStringLiteral("local.task_tracker.Activation");

class TrackerActivation : public QDBusVirtualObject {
public:
    explicit TrackerActivation(Tracker &tracker) : tracker(tracker) {}

    QString introspect(const QString &) const override
    {
        return QStringLiteral(R"(<interface name="local.task_tracker.Activation"><method name="Reveal"/></interface>)");
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &bus) override
    {
        if (message.interface() != activationInterface || message.member() != QStringLiteral("Reveal")
            || !message.arguments().isEmpty())
            return false;
        tracker.reveal();
        bus.send(message.createReply());
        return true;
    }

private:
    Tracker &tracker;
};

bool revealExisting(const QDBusConnection &bus, const QString &service)
{
    if (!bus.isConnected())
        return false;
    auto message = QDBusMessage::createMethodCall(service, activationPath, activationInterface, QStringLiteral("Reveal"));
    message.setAutoStartService(false);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto reply = bus.call(message, QDBus::Block, 1000);
        if (reply.type() == QDBusMessage::ReplyMessage)
            return true;
        if (reply.errorName() != QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown")
            && reply.errorName() != QStringLiteral("org.freedesktop.DBus.Error.NameHasNoOwner"))
            break;
        // The first launch may still be setting up its window.
        if (attempt < 7)
            QThread::msleep(100);
    }
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Task Tracker"));
    app.setDesktopFileName(QStringLiteral("local.task-tracker"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("A native task overlay for KDE Plasma."));
    parser.addHelpOption();
    const QCommandLineOption windowOption(QStringLiteral("window"), QStringLiteral("Use a regular always-on-top window."));
    parser.addOption(windowOption);
    parser.process(app);

    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!QDir().mkpath(directory)) {
        QMessageBox::critical(nullptr, app.applicationName(), QStringLiteral("The task directory could not be created."));
        return 1;
    }

    const auto file = QDir(directory).filePath(QStringLiteral("tasks.json"));
    auto bus = QDBusConnection::sessionBus();
    const auto dataId = QCryptographicHash::hash(QFile::encodeName(QDir(directory).canonicalPath()),
                                                QCryptographicHash::Sha256).toHex().left(24);
    const auto service = QStringLiteral("local.task_tracker.instance_%1").arg(QString::fromLatin1(dataId));
    QLockFile lock(QDir(directory).filePath(QStringLiteral(".lock")));
    lock.setStaleLockTime(std::chrono::milliseconds::zero());
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError) {
            if (revealExisting(bus, service))
                return 0;
            QMessageBox::information(nullptr, app.applicationName(),
                                     QStringLiteral("Task Tracker is already running. Close that copy before starting this one."));
        } else {
            QMessageBox::critical(nullptr, app.applicationName(),
                                  QStringLiteral("Task Tracker could not lock its data directory. %1").arg(directory));
        }
        return 1;
    }

    auto initial = QFile::exists(file) ? loadTasks(file) : std::optional<QList<Task>>(examples());
    if (!initial) {
        QMessageBox::critical(nullptr, app.applicationName(),
                              QStringLiteral("The task file could not be read. %1").arg(file));
        return 1;
    }

    const bool useLayer = !parser.isSet(windowOption) && QGuiApplication::platformName() == QStringLiteral("wayland")
        && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(QStringLiteral("KDE"), Qt::CaseInsensitive);
    auto glass = GlassMode::Standard;
    if (useLayer) {
        auto query = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"),
            QStringLiteral("org.kde.kwin.Effects"), QStringLiteral("isEffectLoaded"));
        query.setAutoStartService(false);
        query << QStringLiteral("tasktrackerglass");
        const auto reply = bus.call(query, QDBus::Block, 600);
        if (reply.type() == QDBusMessage::ReplyMessage && reply.arguments().value(0).toBool()) {
            auto debug = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"),
                QStringLiteral("org.kde.kwin.Effects"), QStringLiteral("debug"));
            debug.setAutoStartService(false);
            debug << QStringLiteral("tasktrackerglass") << QStringLiteral("tracker-edge-softness");
            const auto version = bus.call(debug, QDBus::Block, 600);
            glass = version.type() == QDBusMessage::ReplyMessage && version.arguments().value(0).toString() == QStringLiteral("1")
                ? GlassMode::Motion : GlassMode::Refractive;
        }
    }
    Tracker tracker(std::move(*initial), file, glass);
    TrackerActivation activation(tracker);
    const bool registered = bus.registerVirtualObject(activationPath, &activation);
    const bool published = registered && bus.registerService(service);
    tracker.showOverlay(useLayer);
    const int result = app.exec();
    if (published)
        bus.unregisterService(service);
    if (registered)
        bus.unregisterObject(activationPath);
    return result;
}
