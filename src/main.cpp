// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "displaymodule.h"
#include "dccscreen.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName("deepin");
    app.setApplicationName("treeland-output-manager");
    app.setApplicationVersion("0.1.0");

    // 强制走 Treeland 代码路径（本应用只支持 Treeland）。
    qputenv("DDE_CURRENT_COMPOSITOR", "TreeLand");

    // 让 QML 能识别 backend 暴露的类型（不可在 QML 中直接创建）。
    qmlRegisterUncreatableType<dccV25::DccScreen>("TreelandOutputManager", 1, 0, "DccScreen", "Managed by DisplayModule");
    qmlRegisterUncreatableType<dccV25::DccScreenItem>("TreelandOutputManager", 1, 0, "DccScreenItem", "Managed by DisplayModule");

    auto *display = new dccV25::DisplayModule(&app);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("display", display);
    engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    return app.exec();
}
