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

    for (const auto &name : QDir(":/assets").entryList({"*.svg"}, QDir::Files))
        CHECK(!QImage(QString(":/assets/") + name).isNull());
    CHECK(QDir(":/assets").entryList({"*.svg"}, QDir::Files).size() == 23);
    CHECK(QFontInfo(heading("Medium", 40)).styleName() == "Medium");
    CHECK(QFontInfo(heading("SemiBold", 24)).styleName() == "SemiBold");
    CHECK(QFontInfo(display("Light", 24)).styleName() == "Light");
    CHECK(QFontInfo(display("Regular", 24)).styleName() == "Regular");
    CHECK(QFontInfo(display("Medium", 24)).styleName() == "Medium");

    const auto preview = [&](QString name) {
        return argc < 2 || tracker.grab().save(QDir(QString::fromLocal8Bit(argv[1])).filePath(name + ".png"));
    };
    CHECK(preview("default"));
    CHECK(click(tracker, "second Task Do this ..., 25% complete"));
    QTest::qWait(310);
    CHECK(click(tracker, "Delete task"));
    CHECK(findButton(tracker, "Confirm delete task") && !QFile::exists(path));
    CHECK(preview("delete"));
    CHECK(click(tracker, "Delete task"));
    CHECK(click(tracker, "Open task checklist"));
    const QPoint checklistFarEdge(checklistBox.left() + 10, checklistBox.center().y());
    QTest::qWait(65);
    CHECK(tracker.grab().toImage().pixelColor(checklistFarEdge).alpha() == 0);
    QTest::qWait(355);
    CHECK(tracker.grab().toImage().pixelColor(checklistFarEdge).alpha() > 0);
    CHECK(preview("checklist"));
    CHECK(click(tracker, "sub task 2"));
    auto tasks = loadTasks(path);
    CHECK(tasks && (*tasks)[1].percent() == 50);
    CHECK(click(tracker, "Edit sub task 2"));
    auto *line = tracker.findChild<QLineEdit *>();
    CHECK(line && line->isVisible());
    line->setText("Updated item");
    QTest::keyClick(line, Qt::Key_Return);
    CHECK(loadTasks(path)->at(1).checklist.at(1).title == "Updated item");
    CHECK(click(tracker, "Add checklist item"));
    for (auto *edit : tracker.findChildren<QLineEdit *>()) {
        if (edit->isVisible())
            line = edit;
    }
    line->setText("Fifth item");
    QTest::keyClick(line, Qt::Key_Return);
    CHECK(loadTasks(path)->at(1).checklist.last().title == "Fifth item");
    CHECK(click(tracker, "Open task checklist"));

    auto *row = findButton(tracker, "second Task Do this ..., 40% complete");
    CHECK(row);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(row, &leave);
    QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
    QApplication::sendEvent(row, &enter);
    QTest::qWait(350);
    auto *tip = tracker.findChild<QTextEdit *>();
    CHECK(tip && !tip->isVisible());
    CHECK(QTest::qWaitFor([&] { return tip->isVisible(); }, 650));
    CHECK(tip->document()->toMarkdown().contains("**bold**"));
    CHECK(preview("description"));
    CHECK(click(tracker, "Mark as 100% complete"));
    CHECK(loadTasks(path)->at(1).percent() == 100);
    CHECK(click(tracker, "Minimize"));
    CHECK(findButton(tracker, "Restore task list") && !findButton(tracker, "Minimize"));
    QTest::qWait(420);
    CHECK(preview("compact"));
    CHECK(click(tracker, "Restore task list"));

    CHECK(click(tracker, "Add task"));
    CHECK(preview("add"));
    for (auto *edit : tracker.findChildren<QLineEdit *>()) {
        if (edit->isVisible())
            line = edit;
    }
    line->setText("New task");
    QTest::keyClick(line, Qt::Key_Return);
    tasks = loadTasks(path);
    CHECK(tasks && tasks->size() == 5 && tasks->last().title == "New task");
    CHECK(click(tracker, "New task, 0% complete"));
    CHECK(click(tracker, "Delete task"));
    CHECK(click(tracker, "Confirm delete task"));
    CHECK(loadTasks(path)->size() == 4);
    qInfo("Task UI flows, fonts and all 23 SVG assets passed.");
}
