// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WallpaperManager.h"

#include "DisplayWaylandLogging.h"

#include <QDebug>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QScreen>
#include <QtGui/qguiapplication_platform.h>
#include <QtGui/qscreen_platform.h>

namespace {

wl_output *wlOutputFromQScreen(QScreen *screen)
{
    if (!screen)
        return nullptr;

    auto *native = screen->nativeInterface<QNativeInterface::QWaylandScreen>();
    return native ? native->output() : nullptr;
}

bool isOutputAlive(wl_output *output)
{
    if (!output)
        return false;

    for (QScreen *screen : QGuiApplication::screens()) {
        if (wlOutputFromQScreen(screen) == output)
            return true;
    }

    return false;
}

} // namespace

// ── Wallpaper ───────────────────────────────────────────────────────

Wallpaper::Wallpaper(struct ::treeland_wallpaper_v1 *object, wl_output *output, QObject *parent)
    : QObject(parent)
    , QtWayland::treeland_wallpaper_v1(object)
    , mOutput(output)
{
}

Wallpaper::~Wallpaper()
{
    if (isInitialized())
        QtWayland::treeland_wallpaper_v1::destroy();
}

bool Wallpaper::isValid() const
{
    return isInitialized();
}

wl_output *Wallpaper::output() const
{
    return mOutput;
}

QString Wallpaper::fileSource() const
{
    return mFileSource;
}

uint32_t Wallpaper::sourceType() const
{
    return mSourceType;
}

void Wallpaper::treeland_wallpaper_v1_changed(uint32_t role, uint32_t sourceType, const QString &fileSource)
{
    qCInfo(DccDisplayWayland) << "Wallpaper changed:" << mOutput << "role:" << role << "sourceType:" << sourceType << fileSource;
    mSourceType = sourceType;
    mFileSource = fileSource;
    Q_EMIT changed(mFileSource, mSourceType, role);
}

void Wallpaper::treeland_wallpaper_v1_failed(const QString &source, uint32_t error)
{
    qCWarning(DccDisplayWayland) << "Wallpaper failed:" << source << "error:" << error;
    Q_EMIT failed(source, error);
}

// ── WallpaperManager ────────────────────────────────────────────────

WallpaperManager::WallpaperManager(QObject *parent)
    : QWaylandClientExtensionTemplate<WallpaperManager>(1)
{
    setParent(parent);
}

WallpaperManager::~WallpaperManager()
{
    for (auto *wp : mWallpapers) {
        disconnect(wp, &QObject::destroyed, this, nullptr);
    }
    qDeleteAll(mWallpapers);

    if (isInitialized())
        QtWayland::treeland_wallpaper_manager_v1::destroy();
}

Wallpaper *WallpaperManager::getWallpaper(wl_output *output)
{
    if (!output)
        return nullptr;

    void *key = reinterpret_cast<void *>(output);
    if (mWallpapers.contains(key))
        return mWallpapers.value(key);

    // Never name an output whose global the compositor already removed: the
    // request is answered with a fatal protocol error on the whole connection.
    if (!isOutputAlive(output)) {
        qCWarning(DccDisplayWayland) << "skipping get_treeland_wallpaper for a removed output" << output;
        return nullptr;
    }

    auto *obj = QtWayland::treeland_wallpaper_manager_v1::get_treeland_wallpaper(output, nullptr);
    if (!obj)
        return nullptr;

    auto *wallpaper = new Wallpaper(obj, output, this);
    connect(wallpaper, &QObject::destroyed, this, [this, key]() {
        mWallpapers.remove(key);
    });
    mWallpapers.insert(key, wallpaper);
    return wallpaper;
}

void WallpaperManager::removeWallpaper(wl_output *output)
{
    if (!output) {
        return;
    }

    void *key = reinterpret_cast<void *>(output);
    auto *wallpaper = mWallpapers.take(key);
    if (!wallpaper)
        return;

    // The compositor already dropped the wl_output global, so the context is
    // destroyed here rather than through the destroyed() hook above.
    disconnect(wallpaper, &QObject::destroyed, this, nullptr);
    wallpaper->deleteLater();
}
