// SPDX-License-Identifier: MIT
#include <window_system_lua/script_host.hpp>
#include <window_system/window_manager.hpp>
#include <QGuiApplication>
#include <QTimer>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (!window_system_lua::luaTypeDeclarations().startsWith("---@meta\n"))
        return 1;
    // The installed package has no presentation; the manager runs alone.
    window_system::WindowManager windows;
    const auto window = windows.createWindow();
    const auto tab = windows.addTab(window, {"External", "contract", {}});
    if (tab.isNull())
        return 1;
    const auto pane = windows.model().tab(tab)->activePane;
    window_system_lua::ScriptHost host(&windows);
    QObject provider;
    if (!host.registerService(
            "contract.echo",
            [](QString, QVariantList args, QVariantMap) {
                return lua_runtime::ScriptResult{true, {args.value(0)}, {}};
            },
            &provider) ||
        host.runtime()->isLoaded())
        return 2;
    quint64 checkJob = 0;
    QObject::connect(&host, &window_system_lua::ScriptHost::initialized, &app, [&](bool ok, QString error) {
        if (!ok) {
            qWarning().noquote() << error;
            app.exit(3);
            return;
        }
        checkJob = host.run(R"lua(
            local ok,message=pcall(os.exit,1,true)
            assert(not ok and message:find('Unknown Lua host method: app.exit',1,true))
            assert(package.cpath=='')
            assert(type(package.loadlib)=='function' and type(io.open)=='function')
            local nested=coroutine.wrap(function()
                assert(muxora.windows.set_title(nil,'External Lua'))
                assert(muxora.tabs.rename(nil,'Retained content'))
                return muxora.context().tab
            end)
            return nested()
        )lua");
        if (!checkJob)
            app.exit(4);
    });
    QObject::connect(host.runtime(), &lua_runtime::ScriptRuntime::finished, &app,
                     [&](quint64 job, lua_runtime::ScriptResult result) {
                         if (!checkJob || checkJob != job)
                             return;
                         const bool valid =
                             result.ok &&
                             result.values.value(0).toString() == tab.toString(QUuid::WithoutBraces) &&
            windows.windowCaption(window) == QStringLiteral("Retained content — External Lua") &&
            windows.windowOptions(window).title == "External Lua" &&
                             windows.model().tab(tab)->title == "Retained content" &&
                             windows.model().tab(tab)->activePane == pane &&
                             windows.toolbars().size() == 1 &&
                             windows.statusItemIds().contains("user.status");
                         if (!valid)
                             qWarning().noquote() << result.error;
                         app.exit(valid ? 0 : 5);
                     });
    QTimer::singleShot(10000, &app, [&] { app.exit(6); });
    host.initialize(
        "assert(muxora.call('contract.echo','Ready')=='Ready');"
        "assert(muxora.settings.register({id='user.hosts',type='stringList',default={}}));"
        "assert(muxora.settings.update({['user.hosts']={'alpha'}}));"
        "assert(muxora.settings.get('user.hosts')[1]=='alpha');"
        "muxora.commands.register({id='user.action',title='Action'},function()end);"
        "assert(muxora.toolbars.register({id='user.tools',title='Tools',commands={'user.action'}}));"
        "assert(muxora.status.register({id='user.status',text='Ready'}))");
    return app.exec();
}
