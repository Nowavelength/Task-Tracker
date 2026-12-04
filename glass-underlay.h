#pragma once

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <array>

namespace GlassUnderlay {

inline QImage blurPass(const QImage &source, bool horizontal)
{
    QImage result(source.size(), source.format());
    constexpr std::array weights{1, 4, 6, 4, 1};
    for (int y = 0; y < source.height(); ++y) {
        auto *output = reinterpret_cast<QRgb *>(result.scanLine(y));
        std::array<const QRgb *, weights.size()> rows;
        for (int i = 0; i < int(weights.size()); ++i) {
            const int sampleY = horizontal ? y : std::clamp(y + i - 2, 0, source.height() - 1);
            rows[i] = reinterpret_cast<const QRgb *>(source.constScanLine(sampleY));
        }
        for (int x = 0; x < source.width(); ++x) {
            int red = 0, green = 0, blue = 0, alpha = 0;
            for (int i = 0; i < int(weights.size()); ++i) {
                const int sampleX = horizontal ? std::clamp(x + i - 2, 0, source.width() - 1) : x;
                const QRgb pixel = rows[i][sampleX];
                red += qRed(pixel) * weights[i];
                green += qGreen(pixel) * weights[i];
                blue += qBlue(pixel) * weights[i];
                alpha += qAlpha(pixel) * weights[i];
            }
            output[x] = qRgba((red + 8) / 16, (green + 8) / 16, (blue + 8) / 16, (alpha + 8) / 16);
        }
    }
    return result;
}

} // namespace GlassUnderlay

inline void frostUnderlay(QPainter &p, const QImage &scene, const QRectF &pane, qreal radius, qreal opacity)
{
    const qreal dpr = scene.devicePixelRatio();
    const QRectF overlap = QRectF(pane.topLeft() * dpr, pane.size() * dpr)
                               .intersected(QRectF(scene.rect()));
    if (opacity <= 0 || overlap.isEmpty())
        return;

    // Keep the sampling grid fixed as the pane moves. The extra cells cover the blur
    // and refraction, and QImage::copy fills any area beyond the scene with transparency.
    const int step = qRound(5 * dpr);
    const int left = qFloor(overlap.left() / step) - 4;
    const int top = qFloor(overlap.top() / step) - 4;
    const int width = qCeil(overlap.right() / step) + 4 - left;
    const int height = qCeil(overlap.bottom() / step) + 4 - top;
    const QRect crop(left * step, top * step, width * step, height * step);
    const QImage lower = scene.copy(crop).scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage frosted = GlassUnderlay::blurPass(GlassUnderlay::blurPass(lower, true), false);
    {
        QPainter tint(&frosted);
        tint.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        tint.fillRect(frosted.rect(), QColor(0, 0, 0, 46));
    }

    QBrush underlay(frosted);
    const QPointF center = pane.center();
    QTransform refraction;
    refraction.translate(center.x(), center.y());
    refraction.scale(1.018, 1.018);
    refraction.translate(crop.x() / dpr - center.x(), crop.y() / dpr - center.y());
    refraction.scale(step / dpr, step / dpr);
    underlay.setTransform(refraction);

    QPainterPath mask;
    mask.addRoundedRect(pane, radius, radius);
    const qreal strength = std::min(opacity * 8, qreal(1));
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setOpacity(strength);
    // Replace the lower UI, including its alpha. A separate clear would apply the
    // antialiased edge coverage twice and cannot honor the opening/closing fade.
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillPath(mask, underlay);
    p.restore();
}
