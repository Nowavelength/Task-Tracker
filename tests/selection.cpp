#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QTest>
#include <QTemporaryDir>
#include <QFontInfo>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static QAbstractButton *findButton(Tracker &tracker, const QString &name)
{
    for (auto *button : tracker.findChildren<QAbstractButton *>()) {
        if (button->isVisible() && button->accessibleName() == name)
            return button;
    }
    return nullptr;
}

static bool click(Tracker &tracker, const QString &name)
{
    auto *button = findButton(tracker, name);
    if (!button)
        return false;
    QTest::mouseClick(button, Qt::LeftButton);
    QApplication::processEvents();
    return true;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto path = directory.filePath("task-test.json");
    Tracker tracker(examples(), path);
    tracker.showOverlay(false);
    QApplication::processEvents();

    CHECK(!findButton(tracker, "Delete task"));
    const auto ringAt = [&](int x, int y) {
        const auto image = tracker.grab().toImage();

        const auto c = image.pixelColor(x - originX + 2, y - originY + 12);
        return qMax(c.red(), qMax(c.green(), c.blue())) > 130;
    };
    CHECK(ringAt(818, 187) && !ringAt(807, 187));
    CHECK(click(tracker, "second Task Do this ..., 25% complete"));
    QTest::qWait(300);
    CHECK(ringAt(807, 187) && !ringAt(818, 187));
    CHECK(click(tracker, "Third Task Do this t..., 0% complete"));
    QTest::qWait(300);
    CHECK(ringAt(807, 238) && !ringAt(818, 238));
    CHECK(ringAt(818, 187) && !ringAt(807, 187));
    CHECK(click(tracker, "First Task Do this First, 100% complete"));
    QTest::qWait(300);
    CHECK(ringAt(807, 136) && !ringAt(818, 136));
    auto lots = examples();
    for (int i = 0; i < 4; ++i)
        lots.append({QStringLiteral("Extra task %1").arg(i), {}, 0, false, {}});
    Tracker longList(lots, directory.filePath("long.json"));
    longList.showOverlay(false);
    QApplication::processEvents();
    const QString second = "second Task Do this ..., 25% complete";
    auto *row = findButton(longList, second);
    CHECK(row);
    const auto oldY = row->y();
    const QPoint local = row->rect().center();
    QWheelEvent scroll(local, row->mapToGlobal(local), QPoint(0, -15), QPoint(),
                       Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    QApplication::sendEvent(row, &scroll);
    QApplication::processEvents();
    row = findButton(longList, second);
    CHECK(row && row->y() == oldY - 15);
    CHECK(findButton(longList, "Extra task 0, 0% complete"));
    const QPoint point = listViewport.center();
    QWheelEvent end(point, longList.mapToGlobal(point), QPoint(), QPoint(0, -1200),
                    Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&longList, &end);
    CHECK(findButton(longList, "Extra task 3, 0% complete"));
    CHECK(!findButton(longList, second));
    QWheelEvent start(point, longList.mapToGlobal(point), QPoint(), QPoint(0, 1200),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&longList, &start);
    CHECK(findButton(longList, second) && findButton(longList, second)->y() == oldY);
    qInfo("Selection and pixel scrolling passed.");
}
