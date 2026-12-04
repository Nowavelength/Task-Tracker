#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QTemporaryDir>
#include <QTest>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static QAbstractButton *find(Tracker &tracker, const QString &name)
{
    for (auto *button : tracker.findChildren<QAbstractButton *>())
        if (button->isVisible() && button->accessibleName() == name)
            return button;
    return nullptr;
}

static double redGlow(const QImage &image, const QRect &rect)
{
    qsizetype total = 0;
    for (int y = rect.top(); y <= rect.bottom(); ++y)
        for (int x = rect.left(); x <= rect.right(); ++x) {
            const auto pixel = image.pixelColor(x, y);
            total += std::max(pixel.red() - pixel.green(), 0);
        }
    return double(total) / (rect.width() * rect.height());
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir directory;
    Tracker tracker(examples(), directory.filePath("test.json"));
    tracker.showOverlay(false);
    QApplication::processEvents();

    const QString title = "second Task Do this ..., 25% complete";
    auto *row = find(tracker, title);
    CHECK(row);
    row->click();
    QTest::qWait(350);
    auto *arm = find(tracker, "Delete task");
    CHECK(arm);
    arm->click();
    QTest::qWait(300);
    const QRect patch = markBox.adjusted(12, 14, -20, -13);
    const auto uncovered = redGlow(tracker.grab().toImage(), patch);
    CHECK(uncovered > 90);

    row = find(tracker, title);
    CHECK(row);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(row, &leave);
    QEnterEvent enter(QPointF(4, 4), QPointF(4, 4), row->mapToGlobal(QPoint(4, 4)));
    QApplication::sendEvent(row, &enter);
    QTest::qWait(1080);
    CHECK(tracker.findChild<QTextEdit *>()->isVisible());
    const auto throughGlass = redGlow(tracker.grab().toImage(), patch);
    qInfo("Lower red control %.1f uncovered, %.1f through the tooltip.", uncovered, throughGlass);
    CHECK(throughGlass > 9 && throughGlass < uncovered * .65);
    return 0;
}
