#include "tasks.h"

#include <QTemporaryDir>
#include <QTextStream>

#define CHECK(condition) do { if (!(condition)) { qCritical("Check failed: %s", #condition); return 1; } } while (false)

int main()
{
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto path = directory.filePath("tasks.json");
    CHECK(!loadTasks(path).has_value());

    Task task{QStringLiteral("Focus"), QStringLiteral("An **important** task."), 33, true, {}};
    CHECK(task.percent() == 33);
    task.checklist = {{QStringLiteral("Step 1"), true}, {QStringLiteral("Step 2"), false}};
    CHECK(task.percent() == 50);
    task.markComplete();
    CHECK(task.percent() == 100 && !task.now && task.checklist.last().done);
    CHECK(saveTasks(path, {task}));
    const auto saved = loadTasks(path);
    CHECK(saved && saved->size() == 1);
    CHECK(saved->first().description == task.description && saved->first().percent() == 100);
    CHECK(saveTasks(path, {}));
    const auto empty = loadTasks(path);
    CHECK(empty && empty->isEmpty());
    CHECK(!saveTasks(directory.path(), {task}));
}
