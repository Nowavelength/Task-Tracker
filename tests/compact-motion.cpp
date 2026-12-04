#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static QAbstractButton *findButton(Tracker &tracker, const QString &name)
{
    for (auto *button : tracker.findChildren<QAbstractButton *>())
        if (button->isVisible() && button->accessibleName() == name)
            return button;
    return nullptr;
}

static bool hasTaskDot(Tracker &tracker)
{
    const auto image = tracker.grab().toImage();
    for (int y = 6; y < 290; ++y)
        for (int x = 135; x < 412; ++x) {
            const auto color = image.pixelColor(x, y);
            if (color.alpha() > 45 && color.green() > 105 && color.green() > color.red() * 2
                && color.green() > color.blue() * 2)
                return true;
        }
    return false;
}

static void enter(QAbstractButton *button)
{
    QEnterEvent event(QPointF(5, 5), QPointF(5, 5), button->mapToGlobal(QPoint(5, 5)));
    QApplication::sendEvent(button, &event);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir directory;
    auto tasks = examples();
    tasks += examples();
    Tracker tracker(tasks, directory.filePath("tasks.json"));
    tracker.showOverlay(false);
    QApplication::processEvents();

    auto *minimize = findButton(tracker, "Minimize");
    CHECK(minimize);
    minimize->click();
    QElapsedTimer time;
    time.start();
    while (time.elapsed() < 410) {
        if (!hasTaskDot(tracker)) {
            qCritical("The completed status dot vanished in transit at %lld ms.", static_cast<long long>(time.elapsed()));
            return 1;
        }
        QTest::qWait(6);
    }

    auto *compact = findButton(tracker, "Restore task list");
    CHECK(compact);
    enter(compact);
    QTest::qWait(100);
    CHECK(findButton(tracker, "Restore task list"));
    QTest::qWait(420);
    CHECK(findButton(tracker, "Minimize"));
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&tracker, &leave);
    QTest::qWait(250);
    compact = findButton(tracker, "Restore task list");
    CHECK(compact);
    enter(compact);
    QTest::qWait(520);
    auto *row = findButton(tracker, "First Task Do this First, 100% complete");
    CHECK(row);
    row->click();
    QApplication::sendEvent(&tracker, &leave);
    QTest::qWait(250);
    minimize = findButton(tracker, "Minimize");
    CHECK(minimize);
    minimize->click();
    QTest::qWait(420);
    compact = findButton(tracker, "Restore task list");
    CHECK(compact);
    enter(compact);
    const QPoint point = compact->rect().center();
    QWheelEvent wheel(point, compact->mapToGlobal(point), QPoint(-20, 0), QPoint(),
                       Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    QApplication::sendEvent(compact, &wheel);
    QTest::qWait(500);
    CHECK(findButton(tracker, "Restore task list"));
    qInfo("The status dot stays visible in transit, hover expands temporarily, clicking keeps it open, and scrolling keeps it compact.");
}
