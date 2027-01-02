// Time to draw a frame of a large terminal and of many small ones, and how fast
// one takes output.
// Draws into a texture, so that neither a display nor its refresh rate has a
// say. Prints JSON.
#include <terminal_view/terminal_view.hpp>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickGraphicsDevice>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QThread>
#include <algorithm>
#include <cstdio>
#include <dxgi1_4.h>
#include <rhi/qrhi.h>
#include <vector>
#include <wrl/client.h>

using namespace terminal_core;
using terminal_view::TerminalView;

namespace {

constexpr int frames = 600;

class Stage {
public:
    // As many terminals as asked for, which share the size evenly.
    explicit Stage(const QSize& size, int across = 1, int down = 1)
        : window_(&control_)
    {
        window_.setGeometry({{0, 0}, size});
        window_.contentItem()->setSize(size);
        QFont font(QStringLiteral("Cascadia Mono"));
        font.setPointSizeF(10);
        control_.initialize();
        QRhi* rhi = control_.rhi();
        texture_.reset(rhi->newTexture(QRhiTexture::RGBA8, size, 1,
                                       QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        texture_->create();
        stencil_.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size));
        stencil_->create();
        QRhiTextureRenderTargetDescription description{QRhiColorAttachment(texture_.get())};
        description.setDepthStencilBuffer(stencil_.get());
        target_.reset(rhi->newTextureRenderTarget(description));
        pass_.reset(target_->newCompatibleRenderPassDescriptor());
        target_->setRenderPassDescriptor(pass_.get());
        target_->create();
        window_.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target_.get()));
        const QSizeF part(double(size.width()) / across, double(size.height()) / down);
        for (int i = 0; i < across * down; ++i) {
            auto* view = views_.emplace_back(std::make_unique<TerminalView>(window_.contentItem())).get();
            view->setPosition({i % across * part.width(), i / across * part.height()});
            view->setFont(font);
            view->setMinimumContrast(4.5); // As Muxora has it.
            view->setSize(part);
            view->setTerminal(std::make_shared<SharedTerminal>(Options{}));
        }
    }

    ~Stage()
    {
        views_.clear();
        control_.invalidate();
    }

    // Milliseconds from the change to the finished commands. Waiting for the
    // graphics card is left out: that is not time anything else waits for.
    double drawFrame()
    {
        QElapsedTimer timer;
        timer.start();
        QCoreApplication::processEvents();
        control_.polishItems();
        control_.beginFrame();
        control_.sync();
        control_.render();
        control_.endFrame();
        return double(timer.nsecsElapsed()) / 1e6;
    }

    QImage image()
    {
        QImage result;
        drawFrame();
        control_.beginFrame();
        control_.sync();
        control_.render();
        QRhiReadbackResult read;
        QRhiResourceUpdateBatch* batch = control_.rhi()->nextResourceUpdateBatch();
        batch->readBackTexture({texture_.get()}, &read);
        control_.commandBuffer()->resourceUpdate(batch);
        control_.endFrame();
        control_.rhi()->finish();
        const QImage view(reinterpret_cast<const uchar*>(read.data.constData()), read.pixelSize.width(),
                          read.pixelSize.height(), QImage::Format_RGBA8888_Premultiplied);
        return view.copy();
    }

    int count() const { return int(views_.size()); }
    SharedTerminal& terminal(int index = 0) { return *views_.at(size_t(index))->terminal(); }
    const Size& grid() const { return views_.front()->gridSize(); }
    // What this process has on the graphics card.
    double graphicsMegabytes() const
    {
        const auto* handles = static_cast<const QRhiD3D11NativeHandles*>(control_.rhi()->nativeHandles());
        Microsoft::WRL::ComPtr<IDXGIDevice> device;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        Microsoft::WRL::ComPtr<IDXGIAdapter3> memory;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (FAILED(static_cast<IUnknown*>(handles->dev)->QueryInterface(IID_PPV_ARGS(&device)))
            || FAILED(device->GetAdapter(&adapter)) || FAILED(adapter.As(&memory))
            || FAILED(memory->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
            return 0;
        return double(info.CurrentUsage) / 1e6;
    }

private:
    QQuickRenderControl control_;
    QQuickWindow window_;
    std::unique_ptr<QRhiTexture> texture_;
    std::unique_ptr<QRhiRenderBuffer> stencil_;
    std::unique_ptr<QRhiTextureRenderTarget> target_;
    std::unique_ptr<QRhiRenderPassDescriptor> pass_;
    std::vector<std::unique_ptr<TerminalView>> views_;
};

// Text as compilers and listings print it, some of it in colour.
QByteArray line(int number, int columns)
{
    static const QByteArray words = "drwxr-xr-x build target compiling src/terminal.cpp warning: unused 0x7ffe ";
    QByteArray text = "\x1b[3" + QByteArray::number(1 + number % 6) + "m" + QByteArray::number(number) + "\x1b[0m ";
    int written = 8;
    for (int i = number; written < columns - 1; ++i, ++written) {
        if (i % 24 == 0)
            text += "\x1b[38;5;" + QByteArray::number(16 + i % 200) + "m";
        text += words.at(i % words.size());
    }
    return text;
}

// What all threads of this process have used so far.
double processorMs()
{
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto ms = [](const FILETIME& time) {
        return double((quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 1e4;
    };
    return ms(kernel) + ms(user);
}

QJsonObject summary(std::vector<double> times)
{
    std::sort(times.begin(), times.end());
    const auto at = [&](double part) { return times[size_t(double(times.size() - 1) * part)]; };
    return {{"p50Ms", at(0.5)}, {"p95Ms", at(0.95)}, {"maxMs", times.back()}};
}

} // namespace

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    int number = 0;
    const auto page = [&](const Size& grid) {
        QByteArray text = "\x1b[H";
        for (int row = 0; row < grid.rows; ++row)
            text += line(++number * 7, grid.columns) + (row + 1 < grid.rows ? "\r\n" : "");
        return text;
    };
    // Every terminal of the stage gets a change for each frame.
    const auto measure = [&](Stage& stage, auto change) {
        for (int i = 0; i < stage.count(); ++i)
            stage.terminal(i).write(page(stage.grid()));
        for (int i = 0; i < 20; ++i)
            stage.drawFrame();
        std::vector<double> times;
        const double before = processorMs();
        for (int i = 0; i < frames; ++i) {
            for (int terminal = 0; terminal < stage.count(); ++terminal)
                stage.terminal(terminal).write(change(i));
            times.push_back(stage.drawFrame());
        }
        QJsonObject result = summary(std::move(times));
        result["processorMs"] = (processorMs() - before) / frames; // For a frame and the output before it.
        return result;
    };

    QJsonObject many;
    {
        Stage stage({3840, 2160}, 10, 5);
        const Size grid = stage.grid();
        many = {{"terminals", stage.count()}, {"columns", grid.columns}, {"rows", grid.rows}};
        many["wholeScreens"] = measure(stage, [&](int) { return page(grid); });
        many["scrolledLines"] = measure(stage, [&](int) { return "\r\n" + line(++number * 7, grid.columns); });
        many["graphicsMegabytes"] = stage.graphicsMegabytes();
    }

    Stage stage({1920, 1080});
    const Size grid = stage.grid();
    QJsonObject report{{"columns", grid.columns}, {"rows", grid.rows}, {"many", many}};
    report["wholeScreen"] = measure(stage, [&](int) { return page(grid); });
    report["scrolledLine"] = measure(stage, [&](int) { return "\r\n" + line(++number * 7, grid.columns); });
    const auto setHighlights = [&](const QList<HighlightRule>& rules) {
        stage.terminal().access([&](Terminal& terminal) { terminal.setHighlights(rules); });
    };
    setHighlights({{QRegularExpression(QStringLiteral("warning: (\\w+)")), 0xffffcc00, 0},
                   {QRegularExpression(QStringLiteral("0x[0-9a-f]+")), 0, 0xff303060},
                   {QRegularExpression(QStringLiteral("\\berror\\b"), QRegularExpression::CaseInsensitiveOption), 0xffff4040, 0}});
    report["wholeScreenHighlighted"] = measure(stage, [&](int) { return page(grid); });
    report["scrolledLineHighlighted"] = measure(stage, [&](int) { return "\r\n" + line(++number * 7, grid.columns); });
    setHighlights({});
    report["typedCharacter"] = measure(stage, [&](int i) { return i % 100 ? QByteArray("x") : QByteArray("\r\x1b[K"); });
    report["graphicsMegabytes"] = stage.graphicsMegabytes();
    if (argc > 1)
        stage.image().save(QString::fromLocal8Bit(argv[1]));

    // A flood from another thread while frames are drawn one after another.
    QByteArray block;
    while (block.size() < 64 * 1024)
        block += line(++number * 7, grid.columns) + "\r\n";
    constexpr int blocks = 8000;
    qint64 writing = 0;
    const std::unique_ptr<QThread> writer(QThread::create([&] {
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < blocks; ++i)
            stage.terminal().write(block);
        writing = timer.nsecsElapsed();
    }));
    std::vector<double> times;
    writer->start();
    while (!writer->isFinished()) {
        times.push_back(stage.drawFrame());
        QThread::usleep(6000); // About 144 frames per second.
    }
    writer->wait();
    QJsonObject flood = summary(std::move(times));
    flood["megabytesPerSecond"] = double(block.size()) * blocks / 1e6 / (double(writing) / 1e9);
    report["flood"] = flood;

    // Without drawing: what following the lines costs, as a log does.
    const auto take = [&] {
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < blocks; ++i)
            stage.terminal().write(block);
        return double(block.size()) * blocks / 1e6 / (double(timer.nsecsElapsed()) / 1e9);
    };
    const double alone = take();
    qsizetype characters = 0;
    stage.terminal().access([&](Terminal& terminal) {
        terminal.setListener({{}, [&](const QString& line) { characters += line.size(); }});
    });
    report["megabytesPerSecond"] = QJsonObject{{"alone", alone}, {"followed", take()}};

    // The longest step holds up the interface, and the terminal's program.
    stage.terminal().access([&](Terminal& terminal) {
        QElapsedTimer timer;
        timer.start();
        terminal.search({QStringLiteral("target")});
        double longest = 0;
        for (bool more = true; more;) {
            QElapsedTimer step;
            step.start();
            more = terminal.searchOn();
            longest = std::max<double>(longest, double(step.nsecsElapsed()) / 1e6);
        }
        report["search"] = QJsonObject{{"rows", terminal.frame().totalRows}, {"found", terminal.searchProgress().found},
                                       {"ms", double(timer.nsecsElapsed()) / 1e6}, {"longestStepMs", longest}};
        terminal.search({});
    });
    // What the history takes, before and after it was compressed.
    stage.terminal().access([&](Terminal& terminal) {
        const qsizetype before = terminal.memoryBytes();
        QElapsedTimer timer;
        timer.start();
        double longest = 0;
        for (bool more = true; more;) {
            QElapsedTimer step;
            step.start();
            more = terminal.compressHistory();
            longest = std::max<double>(longest, double(step.nsecsElapsed()) / 1e6);
        }
        report["history"] = QJsonObject{{"megabytes", double(before) / 1e6}, {"compressedMegabytes", double(terminal.memoryBytes()) / 1e6},
                                        {"ms", double(timer.nsecsElapsed()) / 1e6}, {"longestStepMs", longest}};
    });

    std::puts(QJsonDocument(report).toJson().constData());
    return 0;
}
