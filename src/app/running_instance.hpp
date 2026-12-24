#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QStringList>
#include <functional>

class QLocalSocket;

namespace muxora {

// One process at a time works with a state directory, or they would overwrite
// each other's layout and settings. Those started later hand over what they
// were asked for.
class RunningInstance final : public QObject {
    Q_OBJECT

public:
    using Handler = std::function<void(const QStringList& arguments, const QString& workingDirectory)>;
    enum class Start { First, HandedOver, NoAnswer };

    explicit RunningInstance(const QString& stateDirectory);

    // Waits while the other one is starting or ending.
    [[nodiscard]] Start start(const QStringList& arguments, int milliseconds = 20000);
    // From now on, and for those who wait already.
    void serve(Handler handler);

private:
    void answer(QLocalSocket* socket);

    QLockFile lock_;
    QLocalServer server_;
    Handler handler_;
};

} // namespace muxora
