// SPDX-FileCopyrightText: 2018 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TreeLandOutputManager.h"

#include "DisplayWaylandLogging.h"

#include <QDebug>

#include "wayland-treeland-output-manager-unstable-v2-client-protocol.h"

// ── ColorControl ──────────────────────────────────────────────

ColorControl::ColorControl(::treeland_output_picture_control_v2 *obj, QObject *parent)
    : QWaylandClientExtensionTemplate<ColorControl>(treeland_output_picture_control_v2_interface.version)
    , QtWayland::treeland_output_picture_control_v2(obj)
{
    setParent(parent);
}

ColorControl::~ColorControl()
{
    if (isInitialized())
        QtWayland::treeland_output_picture_control_v2::destroy();
}

void ColorControl::setBrightness(double brightness)
{
    // An out-of-range value is a fatal protocol error that terminates the
    // connection, so clamp before sending.
    if (brightness < 0.0 || brightness > 100.0) {
        qCWarning(DccDisplayWayland) << "clamping brightness" << brightness << "to [0.0, 100.0]";
        brightness = qBound(0.0, brightness, 100.0);
    }
    qCDebug(DccDisplayWayland) << "ColorControl::setBrightness" << brightness;
    QtWayland::treeland_output_picture_control_v2::set_brightness(wl_fixed_from_double(brightness));
    commit();
}

void ColorControl::setColorTemperature(uint32_t temperature)
{
    // An out-of-range value is a fatal protocol error that terminates the
    // connection, so clamp before sending.
    if (temperature < 1000 || temperature > 20000) {
        qCWarning(DccDisplayWayland) << "clamping color temperature" << temperature << "to [1000, 20000]";
        temperature = qBound<uint32_t>(1000, temperature, 20000);
    }
    qCDebug(DccDisplayWayland) << "ColorControl::setColorTemperature" << temperature;
    QtWayland::treeland_output_picture_control_v2::set_color_temperature(temperature);
    commit();
}

void ColorControl::treeland_output_picture_control_v2_result(uint32_t commitResult)
{
    // The parameter cannot be named "result": it would shadow the
    // result(uint32_t) signal and break the emit below.
    Q_EMIT result(commitResult);
}

void ColorControl::treeland_output_picture_control_v2_color_temperature(uint32_t temperature)
{
    Q_EMIT colorTemperatureChanged(temperature);
}

void ColorControl::treeland_output_picture_control_v2_brightness(int32_t brightness)
{
    Q_EMIT brightnessChanged(wl_fixed_to_double(brightness));
}

// ── TreeLandOutputManager ─────────────────────────────────────

TreeLandOutputManager::TreeLandOutputManager(QObject *parent)
    : QWaylandClientExtensionTemplate<TreeLandOutputManager>(treeland_output_manager_v2_interface.version)
{
    setParent(parent);
}

TreeLandOutputManager::~TreeLandOutputManager()
{
    if (isInitialized())
        QtWayland::treeland_output_manager_v2::destroy();
}

void TreeLandOutputManager::setPrimaryOutput(const QString &uuid)
{
    qCDebug(DccDisplayWayland) << "TreeLandOutputManager::setPrimaryOutput" << uuid;
    QtWayland::treeland_output_manager_v2::set_primary_output(uuid);
}

ColorControl *TreeLandOutputManager::getPictureControl(const QString &uuid)
{
    if (uuid.isEmpty())
        return nullptr;

    auto *pictureControl = get_picture_control(uuid);
    if (!pictureControl)
        return nullptr;

    return new ColorControl(pictureControl, this);
}

void TreeLandOutputManager::treeland_output_manager_v2_primary_output(const QString &uuid)
{
    qCDebug(DccDisplayWayland) << "TreeLandOutputManager::primary output changed" << uuid;
    mPrimaryOutput = uuid;
    Q_EMIT primaryOutputChanged(uuid);
}

void TreeLandOutputManager::treeland_output_manager_v2_primary_output_failed(uint32_t reason)
{
    qCWarning(DccDisplayWayland) << "TreeLandOutputManager::set_primary_output rejected, reason" << reason;
}
