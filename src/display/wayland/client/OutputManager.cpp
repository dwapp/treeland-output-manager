// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OutputManager.h"

#include "DisplayWaylandLogging.h"

#include <QDebug>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(DccDisplayWayland, "dcc-display-wayland")

/**
 * Output Manager
 * This is the beginning of all our operations.
 * Bound as a Qt Wayland client extension.
 */

OutputManager::OutputManager(QObject *parent)
    : QWaylandClientExtensionTemplate<OutputManager>(2)
{
    setParent(parent);
    connect(this, &OutputManager::activeChanged, this, [this] {
        if (!isActive())
            clearHeads();
    });
}

OutputManager::~OutputManager()
{
    clearHeads();
}

QList<OutputHead *> OutputManager::heads()
{
    return mHeads;
}

OutputConfiguration *OutputManager::createConfiguration()
{
    // The extension holds no bound proxy until activeChanged reports it active,
    // and loses it again once the compositor removes the global.
    if (!isActive()) {
        qCWarning(DccDisplayWayland) << "OutputManager is not active, cannot create a configuration";
        return nullptr;
    }

    qCDebug(DccDisplayWayland) << "OutputManager::createConfiguration serial:" << mSerial;
    return new OutputConfiguration(QtWayland::zwlr_output_manager_v1::create_configuration(mSerial), this);
}

void OutputManager::stop()
{
    qCDebug(DccDisplayWayland) << "OutputManager::stop";
    QtWayland::zwlr_output_manager_v1::stop();
}

::zwlr_output_manager_v1 *OutputManager::get()
{
    return object();
}

void OutputManager::zwlr_output_manager_v1_head(struct ::zwlr_output_head_v1 *head)
{
    auto *opHead = new OutputHead(head, this);

    mHeads << opHead;
    qCInfo(DccDisplayWayland) << "OutputHead added:" << opHead << "total:" << mHeads.count();
    connect(opHead, &OutputHead::finished, this, [this, opHead]() {
        mHeads.removeAll(opHead);
        opHead->deleteLater();
    });

    Q_EMIT headAttached(opHead);
}

void OutputManager::zwlr_output_manager_v1_done(uint32_t serial)
{
    mSerial = serial;
    mIsDone = true;
    qCDebug(DccDisplayWayland) << "OutputManager::done serial:" << serial;

    Q_EMIT done();
}

void OutputManager::zwlr_output_manager_v1_finished()
{
    qCDebug(DccDisplayWayland) << "OutputManager::finished";
    clearHeads();
}

void OutputManager::clearHeads()
{
    const auto oldHeads = mHeads;
    mHeads.clear();
    qDeleteAll(oldHeads);
}

/**
 * Output Head
 * Heads are obtained from OutputManager class, via signals,
 * or via OutputManager::heads() function;
 */

OutputHead::OutputHead(struct ::zwlr_output_head_v1 *head, QObject *parent)
    : QObject(parent)
    , QtWayland::zwlr_output_head_v1(head)
{
}

OutputHead::~OutputHead()
{
    if (isInitialized() && !mFinished)
        release();
}

QVariant OutputHead::property(OutputHead::Property prop)
{
    if (prop == OutputHead::Modes) {
        return QVariant::fromValue<QList<OutputMode *>>(mModes);
    }

    if (prop == OutputHead::CurrentMode) {
        return QVariant::fromValue<OutputMode *>(mCurrentMode);
    }

    return mPropsMap.value(static_cast<int>(prop));
}

::zwlr_output_head_v1 *OutputHead::get()
{
    return object();
}

void OutputHead::zwlr_output_head_v1_name(const QString &name)
{
    mPropsMap[OutputHead::Name] = name;
    Q_EMIT changed(OutputHead::Name);
}

void OutputHead::zwlr_output_head_v1_description(const QString &description)
{
    mPropsMap[OutputHead::Description] = description;
    Q_EMIT changed(OutputHead::Description);
}

void OutputHead::zwlr_output_head_v1_physical_size(int32_t width, int32_t height)
{
    mPropsMap[OutputHead::PhysicalSize] = QSize(width, height);
    Q_EMIT changed(OutputHead::PhysicalSize);
}

void OutputHead::zwlr_output_head_v1_mode(struct ::zwlr_output_mode_v1 *mode)
{
    auto *opMode = new OutputMode(mode, this);
    connect(opMode, &OutputMode::finished, this, [this, opMode]() {
        mModes.removeAll(opMode);
        opMode->deleteLater();
    });
    mModes << opMode;

    Q_EMIT changed(OutputHead::Modes);
}

void OutputHead::zwlr_output_head_v1_enabled(int32_t enabled)
{
    mPropsMap[OutputHead::Enabled] = enabled != 0;
    Q_EMIT changed(OutputHead::Enabled);
}

void OutputHead::zwlr_output_head_v1_current_mode(struct ::zwlr_output_mode_v1 *mode)
{
    mCurrentMode = nullptr;
    for (auto *m : mModes) {
        if (m->get() == mode) {
            mCurrentMode = m;
            break;
        }
    }

    Q_EMIT changed(OutputHead::CurrentMode);
}

void OutputHead::zwlr_output_head_v1_position(int32_t x, int32_t y)
{
    mPropsMap[OutputHead::Position] = QPoint(x, y);
    Q_EMIT changed(OutputHead::Position);
}

void OutputHead::zwlr_output_head_v1_transform(int32_t transform)
{
    mPropsMap[OutputHead::Transform] = transform;
    Q_EMIT changed(OutputHead::Transform);
}

void OutputHead::zwlr_output_head_v1_scale(wl_fixed_t scale)
{
    mPropsMap[OutputHead::Scale] = wl_fixed_to_double(scale);
    Q_EMIT changed(OutputHead::Scale);
}

void OutputHead::zwlr_output_head_v1_finished()
{
    mFinished = true;
    Q_EMIT finished();
}

void OutputHead::zwlr_output_head_v1_make(const QString &make)
{
    mPropsMap[OutputHead::Make] = make;
    Q_EMIT changed(OutputHead::Make);
}

void OutputHead::zwlr_output_head_v1_model(const QString &model)
{
    mPropsMap[OutputHead::Model] = model;
    Q_EMIT changed(OutputHead::Model);
}

void OutputHead::zwlr_output_head_v1_serial_number(const QString &serialNumber)
{
    mPropsMap[OutputHead::SerialNumber] = serialNumber;
    Q_EMIT changed(OutputHead::SerialNumber);
}

void OutputHead::zwlr_output_head_v1_adaptive_sync(uint32_t state)
{
    Q_UNUSED(state)
}

/**
 * Output Mode
 * This describes a mode of an output head.
 * Obtained from OutputHead::property( Modes )
 * or from OutputHead::property( CurrentMode )
 */

OutputMode::OutputMode(struct ::zwlr_output_mode_v1 *mode, QObject *parent)
    : QObject(parent)
    , QtWayland::zwlr_output_mode_v1(mode)
{
}

OutputMode::~OutputMode()
{
    if (isInitialized() && !mFinished)
        release();
}

QSize OutputMode::size()
{
    return mSize;
}

int32_t OutputMode::refreshRate()
{
    return mRefreshRate;
}

bool OutputMode::isPreferred()
{
    return mIsPreferred;
}

::zwlr_output_mode_v1 *OutputMode::get()
{
    return object();
}

void OutputMode::zwlr_output_mode_v1_size(int32_t width, int32_t height)
{
    mSize = QSize(width, height);
    Q_EMIT sizeChanged(mSize);
}

void OutputMode::zwlr_output_mode_v1_refresh(int32_t refresh)
{
    mRefreshRate = refresh;
    Q_EMIT refreshRateChanged(refresh);
}

void OutputMode::zwlr_output_mode_v1_preferred()
{
    mIsPreferred = true;
    Q_EMIT setAsPreferred();
}

void OutputMode::zwlr_output_mode_v1_finished()
{
    mFinished = true;
    Q_EMIT finished();
}

/**
 * Output Configuration
 * We can configure all the outputs using this object
 * Obtained from OutputManager::createConfiguration()
 */

OutputConfiguration::OutputConfiguration(struct ::zwlr_output_configuration_v1 *config, QObject *parent)
    : QObject(parent)
    , QtWayland::zwlr_output_configuration_v1(config)
{
}

OutputConfiguration::~OutputConfiguration()
{
    if (isInitialized())
        destroy();
}

OutputConfigurationHead *OutputConfiguration::enableHead(OutputHead *head)
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::enableHead";
    return new OutputConfigurationHead(QtWayland::zwlr_output_configuration_v1::enable_head(head->get()), this);
}

void OutputConfiguration::disableHead(OutputHead *head)
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::disableHead";
    QtWayland::zwlr_output_configuration_v1::disable_head(head->get());
}

void OutputConfiguration::apply()
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::apply";
    QtWayland::zwlr_output_configuration_v1::apply();
}

void OutputConfiguration::test()
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::test";
    QtWayland::zwlr_output_configuration_v1::test();
}

void OutputConfiguration::zwlr_output_configuration_v1_succeeded()
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::succeeded";
    Q_EMIT succeeded();
}

void OutputConfiguration::zwlr_output_configuration_v1_failed()
{
    qCWarning(DccDisplayWayland) << "OutputConfiguration::failed";
    Q_EMIT failed();
}

void OutputConfiguration::zwlr_output_configuration_v1_cancelled()
{
    qCDebug(DccDisplayWayland) << "OutputConfiguration::cancelled";
    Q_EMIT canceled();
}

/**
 * Output Configuration Head
 * We can set the resolution and refresh rate for a given head
 * Obtained from OutputConfiguration::enableHead()
 */

OutputConfigurationHead::OutputConfigurationHead(struct ::zwlr_output_configuration_head_v1 *configHead, QObject *parent)
    : QObject(parent)
    , QtWayland::zwlr_output_configuration_head_v1(configHead)
{
}

OutputConfigurationHead::~OutputConfigurationHead()
{
    if (isInitialized())
        zwlr_output_configuration_head_v1_destroy(object());
}

void OutputConfigurationHead::setMode(OutputMode *mode)
{
    qCDebug(DccDisplayWayland) << "OutputConfigurationHead::setMode" << mode->size() << mode->refreshRate();
    QtWayland::zwlr_output_configuration_head_v1::set_mode(mode->get());
}

void OutputConfigurationHead::setCustomMode(QSize size, int32_t refresh)
{
    qCDebug(DccDisplayWayland) << "OutputConfigurationHead::setCustomMode" << size << refresh;
    QtWayland::zwlr_output_configuration_head_v1::set_custom_mode(size.width(), size.height(), refresh);
}

void OutputConfigurationHead::setPosition(QPoint pos)
{
    qCDebug(DccDisplayWayland) << "OutputConfigurationHead::setPosition" << pos;
    QtWayland::zwlr_output_configuration_head_v1::set_position(pos.x(), pos.y());
}

void OutputConfigurationHead::setTransform(int32_t transform)
{
    qCDebug(DccDisplayWayland) << "OutputConfigurationHead::setTransform" << transform;
    QtWayland::zwlr_output_configuration_head_v1::set_transform(transform);
}

void OutputConfigurationHead::setScale(qreal scale)
{
    qCDebug(DccDisplayWayland) << "OutputConfigurationHead::setScale" << scale;
    QtWayland::zwlr_output_configuration_head_v1::set_scale(wl_fixed_from_double(scale));
}
