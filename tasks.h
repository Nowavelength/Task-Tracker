#pragma once

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <optional>

struct ChecklistItem {
    QString title;
    bool done = false;
};

struct Task {
    QString title;
    QString description;
    int manualPercent = 0;
    bool now = false;
    QList<ChecklistItem> checklist;

    int percent() const
    {
        if (checklist.isEmpty())
            return manualPercent;
        const auto done = std::count_if(checklist.begin(), checklist.end(),
                                        [](const auto &item) { return item.done; });
        return int(100 * done / checklist.size());
    }

    void markComplete()
    {
        manualPercent = 100;
        now = false;
        for (auto &item : checklist)
            item.done = true;
    }
};

inline std::optional<QList<Task>> loadTasks(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;

    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray())
        return std::nullopt;

    QList<Task> tasks;
    for (const auto &value : document.array()) {
        const auto object = value.toObject();
        const auto title = object.value("title").toString().trimmed();
        if (title.isEmpty() || !object.value("checklist").isArray())
            return std::nullopt;
        const int percent = std::clamp(object.value("percent").toInt(), 0, 100);
        Task task{title, object.value("description").toString(), percent,
                  object.value("now").toBool(), {}};

        for (const auto &entry : object.value("checklist").toArray()) {
            const auto item = entry.toObject();
            const auto itemTitle = item.value("title").toString().trimmed();
            if (itemTitle.isEmpty())
                return std::nullopt;
            task.checklist.append({itemTitle, item.value("done").toBool()});
        }

        tasks.append(task);
    }
    return tasks;
}

inline bool saveTasks(const QString &path, const QList<Task> &tasks)
{
    QJsonArray array;
    for (const auto &task : tasks) {
        QJsonArray checklist;
        for (const auto &item : task.checklist)
            checklist.append(QJsonObject{{"title", item.title}, {"done", item.done}});

        array.append(QJsonObject{{"title", task.title}, {"description", task.description},
                                 {"percent", task.manualPercent}, {"now", task.now},
                                 {"checklist", checklist}});
    }

    QSaveFile file(path);
    const auto bytes = QJsonDocument(array).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
