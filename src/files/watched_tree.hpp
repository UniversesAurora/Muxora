#pragma once

#include <QObject>
#include <QStringList>
#include <memory>

namespace muxora {

// Tells in which directories below one of this computer something changes,
// without opening any file.
class WatchedTree final : public QObject {
    Q_OBJECT

public:
    explicit WatchedTree(const QString& directory, QObject* parent = nullptr);
    ~WatchedTree() override;

    // Not when it cannot be watched, or is gone.
    [[nodiscard]] bool watching() const;

signals:
    // Relative, an empty one for the directory itself. None: there was too much
    // to say where.
    void changed(const QStringList& directories);
    void lost();

private:
    struct System;
    std::unique_ptr<System> system_;
};

} // namespace muxora
