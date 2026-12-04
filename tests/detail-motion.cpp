#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QTemporaryDir>
#include <QTest>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static QAbstractButton *button(Tracker &tracker, const QString &name)
{
    for (auto *child : tracker.findChildren<QAbstractButton *>())
        if (child->isVisible() && child->accessibleName() == name)
            return child;
    return nullptr;
}

static QRect detailBounds(Tracker &tracker)
{
    const auto image = tracker.grab().toImage();
    QRect bounds;
    for (int y = listBox.bottom() + 1; y <= detailBox.bottom() + 2; ++y)
        for (int x = detailBox.left() - 1; x <= detailBox.right() + 1; ++x)
            if (image.pixelColor(x, y).alpha() > 30)
                bounds |= QRect(x, y, 1, 1);
    return bounds;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir directory;
    const auto path = directory.filePath("tasks.json");
    Tracker tracker(examples(), path);
    tracker.showOverlay(false);
    QApplication::processEvents();

    auto *row = button(tracker, "second Task Do this ..., 25% complete");
    CHECK(row);
    row->click();
    QTest::qWait(85);
    const auto emerging = detailBounds(tracker);
    CHECK(!emerging.isEmpty());
    auto *emergingMark = button(tracker, "Mark as 100% complete");
    CHECK(emergingMark && emergingMark->width() < markBox.width());
    QTest::qWait(330);
    const auto settled = detailBounds(tracker);
    CHECK(emerging.width() + 6 < settled.width() && emerging.top() < settled.top());

    const auto sample = [&tracker](QPoint point) { return tracker.grab().toImage().pixelColor(point); };
    const QPoint edge(markBox.left() + 2, markBox.center().y());
    const QPoint face(markBox.left() + 14, markBox.center().y());
    const QRect title = box(826, 362, 145, 36);
    const auto normalTitle = tracker.grab().toImage().copy(title);
    const auto initial = sample(face);
    CHECK(initial.green() > initial.red());
    const auto hover = [](QWidget *widget, bool inside) {
        const auto point = widget->rect().center();
        QEnterEvent enter(point, point, widget->mapToGlobal(point));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(widget, inside ? &enter : &leave);
    };
    auto *checklist = button(tracker, "Open task checklist");
    CHECK(checklist);
    hover(checklist, true);
    QTest::qWait(320);
    const auto checklistHint = tracker.grab().toImage().copy(title);
    CHECK(checklistHint != normalTitle);
    CHECK(!button(tracker, "sub task 1"));
    hover(checklist, false);
    auto *arm = button(tracker, "Delete task");
    CHECK(arm);
    hover(arm, true);
    QTest::qWait(320);
    const auto deleteHint = tracker.grab().toImage().copy(title);
    CHECK(deleteHint != checklistHint && deleteHint != normalTitle);
    int redPixels = 0;
    for (int y = 0; y < deleteHint.height(); ++y)
        for (int x = 0; x < deleteHint.width(); ++x) {
            const auto pixel = deleteHint.pixelColor(x, y);
            redPixels += pixel.red() > pixel.green() + 50 && pixel.alpha() > 75;
        }
    CHECK(redPixels > 15 && !button(tracker, "Confirm delete task") && !QFile::exists(path));
    hover(arm, false);
    QTest::qWait(320);
    CHECK(tracker.grab().toImage().copy(title) == normalTitle);
    hover(arm, true);
    QTest::qWait(100);
    arm->click();
    CHECK(!QFile::exists(path));
    CHECK(sample(face).green() > sample(face).red());
    QTest::qWait(95);
    const auto transition = sample(face);
    CHECK(transition.red() > initial.red() && transition.green() < initial.green());
    QTest::qWait(57);
    const auto midway = tracker.grab().toImage();
    bool brightStroke = false;
    for (int x = 35; x <= 39; ++x) {
        const auto pixel = midway.pixelColor(markBox.topLeft() + QPoint(x, 47));
        brightStroke |= pixel.red() > 220 && pixel.green() > 220 && pixel.blue() > 220;
    }
    CHECK(brightStroke);
    QTest::qWait(210);
    CHECK(sample(face).red() > sample(face).green());
    CHECK(tracker.grab().toImage().copy(title) != normalTitle);
    arm = button(tracker, "Delete task");
    CHECK(arm);
    arm->click();
    QTest::qWait(280);

    auto *complete = button(tracker, "Mark as 100% complete");
    CHECK(complete);
    QTest::mousePress(complete, Qt::LeftButton);
    const auto rest = sample(edge);
    QTest::qWait(95);
    CHECK(sample(edge).green() < rest.green());
    QTest::mouseRelease(complete, Qt::LeftButton);
    CHECK(loadTasks(path)->at(1).percent() == 100);
    qInfo("Detail geometry settles, delete confirmation blends in, and the completion button compresses on press.");
    return 0;
}
