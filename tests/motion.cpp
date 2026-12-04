#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QTest>
#include <QTemporaryDir>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static bool click(Tracker &tracker, const QString &name)
{
    for (auto *button : tracker.findChildren<QAbstractButton *>()) {
        if (button->isVisible() && button->accessibleName() == name) {
            button->click();
            return true;
        }
    }
    return false;
}

static bool clearAt(Tracker &tracker, const QRect &area)
{
    const auto image = tracker.grab().toImage();
    const QRect checked = area.intersected(image.rect());
    for (int y = checked.top(); y <= checked.bottom(); ++y)
        for (int x = checked.left(); x <= checked.right(); ++x)
            if (image.pixelColor(x, y).alpha() != 0)
                return false;
    return true;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    for (int duration : {380, 315}) {
        PanelSpring spring(duration);
        CHECK(spring.motionBlur() == 0);
        spring.retarget(1);
        spring.setCurrentTime(0);
        CHECK(spring.motionBlur() == 0);
        spring.setCurrentTime(7);
        const qreal onset = spring.motionBlur();
        spring.setCurrentTime(42);
        const qreal peak = spring.motionBlur();
        CHECK(onset > 0 && peak > onset && peak <= 1);
        spring.retarget(0);
        CHECK(qAbs(spring.motionBlur() - peak) < .001);
        spring.setCurrentTime(duration - 20);
        CHECK(spring.motionBlur() < onset);
        spring.setCurrentTime(duration);
        CHECK(spring.motionBlur() == 0);

        spring.snap(1);
        spring.retarget(0);
        spring.setCurrentTime(42);
        CHECK(qAbs(spring.motionBlur() - peak) < .001);
        spring.setCurrentTime(duration);
        CHECK(spring.motionBlur() == 0);
    }

    PanelMotionBlur blur;
    for (qreal dpr : {1.0, 1.5, 2.0}) {
        QImage frame(QSize(qCeil(16 * dpr), qCeil(16 * dpr)), QImage::Format_ARGB32_Premultiplied);
        frame.setDevicePixelRatio(dpr);
        const auto paintLine = [&](qreal reach) {
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            blur.paint(painter, QRect(1, 1, 14, 14), reach, [](QPainter &layer) {
                layer.fillRect(QRect(4, 7, 8, 2), Qt::white);
            });
        };
        const int sampleX = qRound(7 * dpr);
        const int above = qFloor(7 * dpr) - 1;
        const int below = qCeil(9 * dpr);
        paintLine(0);
        CHECK(frame.pixelColor(sampleX, above).alpha() == 0);
        CHECK(frame.pixelColor(sampleX, below).alpha() == 0);
        paintLine(1.75);
        const int trail = frame.pixelColor(sampleX, above).alpha();
        CHECK(trail > 0);
        CHECK(frame.pixelColor(sampleX, below).alpha() > 0);
        CHECK(frame.pixelColor(sampleX, qRound(8 * dpr) - 1).alpha() > 130);
        CHECK(frame.pixelColor(0, above).alpha() == 0);
        if (dpr == 1) {
            paintLine(.65);
            const int faintTrail = frame.pixelColor(sampleX, above).alpha();
            CHECK(faintTrail > 0 && faintTrail < trail);
        }
        paintLine(0);
        CHECK(frame.pixelColor(sampleX, qRound(8 * dpr) - 1).alpha() == 255);
        CHECK(frame.pixelColor(sampleX, above).alpha() == 0);
        CHECK(frame.pixelColor(sampleX, below).alpha() == 0);
    }

    QTemporaryDir directory;
    CHECK(directory.isValid());
    Tracker tracker(examples(), directory.filePath("test.json"));
    tracker.showOverlay(false);
    QApplication::processEvents();
    const auto sampleDetail = detailBox.adjusted(55, 18, -66, -16);
    const auto lowerList = listBox.adjusted(30, 155, -30, -15);

    CHECK(clearAt(tracker, sampleDetail));
    CHECK(click(tracker, "second Task Do this ..., 25% complete"));
    CHECK(click(tracker, "Close task detail"));
    QTest::qWait(330);
    CHECK(clearAt(tracker, sampleDetail));
    CHECK(!clearAt(tracker, lowerList));

    CHECK(click(tracker, "Third Task Do this t..., 0% complete"));
    QTest::qWait(55);
    CHECK(click(tracker, "second Task Do this ..., 25% complete"));
    CHECK(click(tracker, "First Task Do this First, 100% complete"));
    QTest::qWait(320);
    const auto paint = tracker.grab().toImage();
    CHECK(paint.pixelColor(807 - originX + 2, 136 - originY + 12).green() > 140);
    CHECK(!clearAt(tracker, sampleDetail));

    CHECK(click(tracker, "Close task detail"));
    QTest::qWait(110);
    CHECK(!clearAt(tracker, lowerList));
    QTest::qWait(230);
    CHECK(clearAt(tracker, sampleDetail));

    CHECK(click(tracker, "Minimize"));
    CHECK(click(tracker, "Restore task list"));
    QTest::qWait(420);
    CHECK(!clearAt(tracker, lowerList));
    CHECK(click(tracker, "Minimize"));
    QTest::qWait(95);
    CHECK(click(tracker, "Restore task list"));
    QTest::qWait(105);
    CHECK(click(tracker, "Minimize"));
    QTest::qWait(410);
    CHECK(clearAt(tracker, lowerList) && clearAt(tracker, sampleDetail));
    tracker.reveal();
    QTest::qWait(410);
    CHECK(!clearAt(tracker, lowerList) && clearAt(tracker, sampleDetail));

    Tracker empty({}, directory.filePath("empty.json"));
    empty.showOverlay(false);
    QApplication::processEvents();
    CHECK(!click(empty, "Delete task"));
    CHECK(click(empty, "Minimize"));
    QTest::qWait(400);
    CHECK(click(empty, "Restore task list"));
    QTest::qWait(400);
    CHECK(click(empty, "Add task"));
    auto *field = empty.findChild<QLineEdit *>();
    CHECK(field);
    field->setText("   ");
    QTest::keyClick(field, Qt::Key_Return);
    CHECK(field->isVisible() && !QFile::exists(directory.filePath("empty.json")));
    field->setText("First real task");
    QTest::keyClick(field, Qt::Key_Return);
    CHECK(loadTasks(directory.filePath("empty.json"))->first().title == "First real task");

    qInfo("Rapid reversals, detail close, backing clear and empty list passed.");
    return 0;
}
