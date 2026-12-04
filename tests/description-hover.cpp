#define main trackerApplicationEntryPoint
#include "../main.cpp"
#undef main

#include <QTemporaryDir>
#include <QTest>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

static void enter(QWidget *widget)
{
    QEnterEvent e(QPointF(5, 5), QPointF(5, 5), widget->mapToGlobal(QPoint(5, 5)));
    QApplication::sendEvent(widget, &e);
}

static void leave(QWidget *widget)
{
    QEvent e(QEvent::Leave);
    QApplication::sendEvent(widget, &e);
}

static QAbstractButton *row(Tracker &tracker, const QString &name)
{
    for (auto *button : tracker.findChildren<QAbstractButton *>())
        if (button->isVisible() && button->accessibleName() == name)
            return button;
    return nullptr;
}

static void wheel(QWidget *widget, int amount)
{
    const QPoint p = widget->rect().center();
    QWheelEvent e(p, widget->mapToGlobal(p), QPoint(0, amount), QPoint(),
                  Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    QApplication::sendEvent(widget, &e);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir directory;
    auto tasks = examples();
    tasks[1].description = QStringLiteral("Long **Markdown** task description.\n\n").repeated(32);
    tasks += examples();
    tasks[4].title = QStringLiteral("Bottom description");
    tasks[4].description = QStringLiteral("A description for a partially visible row.");
    Tracker tracker(tasks, directory.filePath("tasks.json"));
    tracker.showOverlay(false);
    QApplication::processEvents();
    auto *task = row(tracker, "second Task Do this ..., 25% complete");
    CHECK(task);
    enter(task);
    const QPoint pointer(task->width() - 20, task->height() / 2);
    QMouseEvent move(QEvent::MouseMove, pointer, task->mapToGlobal(pointer), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(task, &move);
    auto *tip = tracker.findChild<QTextEdit *>();
    CHECK(tip);
    auto *cover = tip->parentWidget();
    CHECK(QTest::qWaitFor([&] { return cover->isVisible() && !cover->mask().isEmpty(); }, 1100));
    CHECK(cover->mask().boundingRect().height() < cover->height());
    CHECK(cover->mask().boundingRect().left() > 0);
    CHECK(QTest::qWaitFor([&] {
        const auto height = cover->mask().boundingRect().height();
        return height > 100 && height < 200;
    }, 250));
    const auto projectedText = tracker.grab().toImage();
    tip->clear();
    const auto glassOnly = tracker.grab().toImage();
    tip->setMarkdown(tasks[1].description);
    const auto exposed = cover->mask().translated(cover->pos());
    const auto inside = exposed & exposed.translated(-5, 0) & exposed.translated(5, 0);
    int changed = 0;
    for (int y = cover->geometry().top(); y <= cover->geometry().bottom(); ++y)
        for (int x = cover->geometry().left(); x <= cover->geometry().right(); ++x)
            if (projectedText.pixel(x, y) != glassOnly.pixel(x, y)) {
                CHECK(inside.contains(QPoint(x, y)));
                ++changed;
            }
    CHECK(changed > 15);
    CHECK(QTest::qWaitFor([&] { return tip->isVisible() && cover->mask().boundingRect() == cover->rect(); }, 500));

    leave(task);
    QTest::qWait(185);
    CHECK(tip->isVisible());
    enter(cover);
    enter(tip);
    enter(tip->viewport());
    leave(tip);
    const int before = tip->verticalScrollBar()->value();
    CHECK(tip->verticalScrollBar()->maximum() > before);
    wheel(tip->viewport(), -85);
    CHECK(tip->verticalScrollBar()->value() > before);
    QTest::qWait(400);
    CHECK(tip->isVisible());

    auto *bar = tip->verticalScrollBar();
    bar->setValue(bar->maximum());
    wheel(tip->viewport(), -500);
    QTest::qWait(400);
    CHECK(tip->isVisible());
    CHECK(row(tracker, "First Task Do this First, 100% complete"));
    leave(cover);
    QTest::qWait(570);
    CHECK(!tip->isVisible());

    auto *first = row(tracker, "First Task Do this First, 100% complete");
    CHECK(first);
    wheel(first, -20);
    auto *bottom = row(tracker, "Bottom description, 100% complete");
    CHECK(bottom);
    enter(bottom);
    QTest::qWait(1165);
    CHECK(tip->isVisible() && tracker.rect().contains(cover->geometry()));
    qInfo("The description grows from the pointer, scrolls, and stays inside the window for clipped rows.");
    return 0;
}
