// SPDX-FileCopyrightText: 2018 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "displayworker.h"

#include "displaymodel.h"
#include "wallpaperthumbnailutils.h"

#include <OutputManager.h>
#include <TreeLandOutputManager.h>
#include <OutputGroupManager.h>
#include <WallpaperManager.h>
#include <TreelandOutputUuidHead.h>
#include <QtGui/qguiapplication_platform.h>
#include <QtGui/qscreen_platform.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QPointer>
#include <QScreen>
#include <QXmlStreamReader>
#include <QtConcurrent/QtConcurrent>

Q_LOGGING_CATEGORY(DdcDisplayWorker, "dcc-display-worker")

static const QString EyeProtectionConfig = "/usr/share/dde-wloutput-daemon/eyeprotection.xml";
static const QString SysLiveWallpaperDir = "/usr/share/wallpapers/deepin-livewallpapers";

static const QStringList videoSuffixes = { "mp4", "mov", "avi", "webm", "mkv" };

static bool isVideoFile(const QString &path)
{
    return videoSuffixes.contains(QFileInfo(path).suffix().toLower());
}

static constexpr uint32_t WallpaperSourceTypeVideo = 1;

// Treeland reports the same output name through wlr-output-management and
// xdg-output, so QScreen::name() is the identity shared with Monitor.
static bool isSameOutput(dccV25::Monitor *monitor, QScreen *screen)
{
    if (!monitor || !screen)
        return false;

    return monitor->name() == screen->name();
}

static wl_output *wlOutputFromQScreen(QScreen *screen)
{
    if (!screen)
        return nullptr;

    auto *native = screen->nativeInterface<QNativeInterface::QWaylandScreen>();
    return native ? native->output() : nullptr;
}

using namespace dccV25;
DisplayWorker::DisplayWorker(DisplayModel *model, QObject *parent, bool isSync)
    : QObject(parent)
    , m_model(model)
    , m_tcMaxValue(6500)
    , m_tcMinValue(2000)
    , m_defaultMode(3500)
{
    // NOTE: what will it be used?
    Q_UNUSED(isSync)
    initCTMData();

    QSettings settings;
    const int temperatureDefault = settings.value("defaultTemperatureManual", 3500).toInt();
    if (temperatureDefault > 0)
        m_defaultMode = temperatureDefault;

    QMetaObject::invokeMethod(this, "initTreeland", Qt::QueuedConnection);

    m_applyTimeoutTimer.setSingleShot(true);
    m_applyTimeoutTimer.setInterval(5000);
    connect(&m_applyTimeoutTimer, &QTimer::timeout, this, &DisplayWorker::onApplyTimeout);

    connect(this, &DisplayWorker::videoThumbnailReady, this, [this](const QString &videoPath, const QString &thumbnailPath) {
        const auto monitors = m_videoWallpaperMonitors.take(videoPath);
        if (thumbnailPath.isEmpty())
            return;

        for (const auto &monitor : monitors) {
            if (monitor && monitor->wallpaper() == videoPath)
                monitor->setWallpaper(thumbnailPath);
        }
    });
}

DisplayWorker::~DisplayWorker()
{
}

void DisplayWorker::beginApply()
{
    if (m_applying == 0)
        Q_EMIT applyingChanged(true);
    ++m_applying;
    if (!m_applyTimeoutTimer.isActive())
        m_applyTimeoutTimer.start();
}

void DisplayWorker::endApply()
{
    if (m_applying > 0 && --m_applying == 0) {
        m_applyTimeoutTimer.stop();
        Q_EMIT applyingChanged(false);
    }
}

void DisplayWorker::onApplyTimeout()
{
    // The compositor never answered (crash, hot-unplug mid-commit, dropped
    // removed/operation_failed, …). Force-release the applying state so the
    // overlay can never lock the UI permanently. Any still-connected signals
    // are harmless: the endApply() refcount is idempotent.
    if (m_applying > 0) {
        m_applying = 0;
        Q_EMIT applyingChanged(false);
    }
}

// Every wlr-output-management configuration is committed through this helper
// so the applying state covers the whole commit→succeeded/failed/cancelled
// window. Callers do not connect their own deleteLater handlers; the object
// is always destroyed on completion.
void DisplayWorker::applyConfiguration(OutputConfiguration *opCfg)
{
    if (!opCfg)
        return;

    beginApply();
    connect(opCfg, &OutputConfiguration::succeeded, opCfg, &QObject::deleteLater);
    connect(opCfg, &OutputConfiguration::failed, opCfg, &QObject::deleteLater);
    connect(opCfg, &OutputConfiguration::canceled, opCfg, &QObject::deleteLater);
    connect(opCfg, &OutputConfiguration::succeeded, this, &DisplayWorker::endApply);
    connect(opCfg, &OutputConfiguration::failed, this, &DisplayWorker::endApply);
    connect(opCfg, &OutputConfiguration::canceled, this, &DisplayWorker::endApply);
    opCfg->apply();
}

// Commit mirror-group changes through this helper so dissolve/commit also
// drive the applying state. The compositor applies the queued requests
// synchronously and immediately reports the result (state / operation_failed),
// so we release the lock on the next event loop turn; onApplyTimeout() guards
// against a compositor that stays silent.
void DisplayWorker::commitGroup(OutputGroup *group)
{
    if (!group || group->isDissolved())
        return;

    beginApply();
    group->commit();
    QMetaObject::invokeMethod(this, &DisplayWorker::endApply, Qt::QueuedConnection);
}

void DisplayWorker::dissolveGroup(OutputGroup *group)
{
    if (!group || group->isDissolved())
        return;

    beginApply();
    // The compositor answers a dissolve with `removed` (normal) or
    // `operation_failed`; onApplyTimeout() covers the case where neither
    // arrives, e.g. when the group is torn down concurrently.
    connect(group, &OutputGroup::removed, this, &DisplayWorker::endApply);
    connect(group, &OutputGroup::operationFailed, this, &DisplayWorker::endApply);
    group->dissolve();
}

void DisplayWorker::initTreeland()
{
    // treeland协议需要在主线程中初始化
    // 这些扩展通过 Qt Wayland 平台插件已有的 wl_registry 绑定，
    // 控制中心不再自建 registry
    m_outputMgr = new OutputManager(this);
    connect(m_outputMgr, &OutputManager::activeChanged, this, &DisplayWorker::onOutputManagerActive);

    m_treelandOutputMgr = new TreeLandOutputManager(this);
    connect(m_treelandOutputMgr, &TreeLandOutputManager::activeChanged, this, &DisplayWorker::onTreeLandOutputManagerActive);
    connect(m_treelandOutputMgr, &TreeLandOutputManager::primaryOutputChanged, this, &DisplayWorker::updatePrimaryOutput);

    m_uuidHeadMgr = new TreelandOutputUuidHead(this);
    connect(m_uuidHeadMgr, &TreelandOutputUuidHead::uuidChanged, this, &DisplayWorker::onUuidChanged);
    connect(m_uuidHeadMgr, &TreelandOutputUuidHead::activeChanged, this, &DisplayWorker::onUuidHeadMgrActive);

    m_outputGroupMgr = new OutputGroupManager(this);
    connect(m_outputGroupMgr, &OutputGroupManager::activeChanged, this, &DisplayWorker::onOutputGroupManagerActive);

    m_wallpaperMgr = new WallpaperManager(this);
    connect(m_wallpaperMgr, &WallpaperManager::activeChanged, this, &DisplayWorker::onWallpaperManagerActive);

    // wl_output 的生命周期由 Qt 平台插件维护，跟随 QScreen 即可
    connect(qApp, &QGuiApplication::screenAdded, this, &DisplayWorker::screenAdded);
    connect(qApp, &QGuiApplication::screenRemoved, this, &DisplayWorker::screenRemoved);
    for (auto *screen : QGuiApplication::screens())
        screenAdded(screen);
}

DisplayModel *DisplayWorker::model() const
{
    return m_model;
}

void DisplayWorker::active()
{
    // The slider uses a configured lower bound for the brightness scale.
    bool valid = false;
    const double minimum = QSettings().value("minBrightnessValue", 0.1).toDouble(&valid);
    m_model->setMinimumBrightnessScale(valid ? minimum : 0.1);
}

void DisplayWorker::saveChanges()
{
    // Treeland config is applied immediately via the wlr-output-management
    // protocol; there is no daemon-side config snapshot to save or rollback.
}

void DisplayWorker::setMonitorMirroring(Monitor *monitor, const QString &mode, const QString &otherName)
{
    if (!monitor)
        return;

    qCDebug(DdcDisplayWorker) << "set mirroring" << monitor->name() << mode << "peer" << otherName;

    if (mode == QLatin1String("mirror")) {
        // Mirror <other>: this output renders <other>'s content, so it must
        // first leave whatever group it currently belongs to.
        Monitor *source = monitorFromName(otherName);
        if (!source || source == monitor) {
            qCWarning(DdcDisplayWorker) << "cannot mirror: invalid source" << otherName;
            return;
        }
        if (!source->enable()) {
            qCWarning(DdcDisplayWorker) << "cannot mirror: source disabled" << otherName;
            return;
        }
        removeMonitorFromGroup(monitor);
        // A source must not itself be mirroring someone else; if it was,
        // detach it first. If it already heads a group, leave it so its
        // existing mirrors stay intact (COSMIC's many-to-one).
        if (mirroringState(source) == QLatin1String("mirror"))
            removeMonitorFromGroup(source);
        createMirrorGroup(source, { monitor });
        return;
    }

    if (mode == QLatin1String("project")) {
        // Project to <other>: <other> renders this output's content. This
        // output stays wherever it is (typically heading its own group), and
        // only the target joins its group.
        Monitor *mirror = monitorFromName(otherName);
        if (!mirror || mirror == monitor) {
            qCWarning(DdcDisplayWorker) << "cannot project: invalid target" << otherName;
            return;
        }
        if (!mirror->enable()) {
            qCWarning(DdcDisplayWorker) << "cannot project: target disabled" << otherName;
            return;
        }
        // If the target already mirrors a different source, detach it before
        // joining this source's group. Likewise, if this output is itself
        // mirroring someone else, it cannot head a group, so detach it first.
        removeMonitorFromGroup(mirror);
        if (mirroringState(monitor) == QLatin1String("mirror"))
            removeMonitorFromGroup(monitor);
        createMirrorGroup(monitor, { mirror });
        return;
    }

    // "none": leave the group (if any) and re-enable this output so it exits
    // copy mode and becomes a normal extension output again.
    removeMonitorFromGroup(monitor);
    if (m_outputMgr) {
        auto *opCfg = m_outputMgr->createConfiguration();
        if (opCfg) {
            auto *head = m_wl_monitors.value(monitor);
            auto *cfgHead = opCfg->enableHead(head);
            if (cfgHead) {
                OutputMode *preferMode = nullptr;
                const auto modes = head->property(OutputHead::Modes).value<QList<OutputMode *>>();
                for (auto *mode : modes) {
                    preferMode = mode;
                    if (mode->isPreferred())
                        break;
                }
                if (preferMode)
                    cfgHead->setMode(preferMode);
            }
            applyConfiguration(opCfg);
        }
    }
}

Monitor *DisplayWorker::monitorFromName(const QString &name) const
{
    for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
        if (it.key()->name() == name)
            return it.key();
    }
    return nullptr;
}

void DisplayWorker::onWlMonitorListChanged()
{
    if (!m_outputMgr)
        return;

    // Only check new output here, listen OutputHead::finished for remove
    auto heads = m_outputMgr->heads();

    qCDebug(DdcDisplayWorker) << heads.size();
    for (auto *head : heads) {
        bool isNew = true;
        for (const auto *oldHead : m_wl_monitors.values())
            if (head == oldHead) {
                isNew = false;
                break;
            }
        if (isNew) {
            wlMonitorAdded(head);
            if (m_uuidHeadMgr && m_uuidHeadMgr->isActive())
                m_uuidHeadMgr->requestUuid(head->get());
        }
    }
    updateControl();
}

void DisplayWorker::updateWallpaperFromWayland()
{
    for (auto *screen : QGuiApplication::screens())
        ensureWallpaperContext(screen);
}

void DisplayWorker::ensureWallpaperContext(QScreen *screen)
{
    if (!screen || !m_wallpaperMgr || !m_wallpaperMgr->isActive())
        return;

    auto *output = m_screen_outputs.value(screen);
    if (!output)
        return;

    auto *wp = m_wallpaperMgr->getWallpaper(output);
    if (!wp)
        return;

    connect(wp, &Wallpaper::changed, this, &DisplayWorker::onWallpaperChanged, Qt::UniqueConnection);

    if (wp->sourceType() == WallpaperSourceTypeVideo && !wp->fileSource().isEmpty()) {
        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (isSameOutput(it.key(), screen)) {
                it.key()->setWallpaper(resolveVideoThumbnail(wp->fileSource(), it.key()));
                break;
            }
        }
    }
}

void DisplayWorker::onWallpaperChanged(const QString &fileSource, uint32_t sourceType, uint32_t role)
{
    Q_UNUSED(role);
    auto *wp = qobject_cast<Wallpaper *>(sender());
    if (!wp || !wp->output())
        return;

    QScreen *screen = nullptr;
    for (auto it(m_screen_outputs.cbegin()); it != m_screen_outputs.cend(); ++it) {
        if (it.value() == wp->output()) {
            screen = it.key();
            break;
        }
    }

    if (!screen)
        return;

    for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
        if (isSameOutput(it.key(), screen)) {
            QString wallpaper = fileSource;
            if (sourceType == WallpaperSourceTypeVideo) {
                wallpaper = resolveVideoThumbnail(fileSource, it.key());
            }
            it.key()->setWallpaper(wallpaper);
            break;
        }
    }
}

void DisplayWorker::updateOutputGroups()
{
    if (!m_outputGroupMgr)
        return;

    const auto groups = m_outputGroupMgr->groups();
    QMap<QString, QStringList> virtualOutputMap;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        if (it.value()->isDissolved())
            continue;
        // A group maps to one merged screen: the source output plus its
        // mirrors. Keeping the source in the list is what lets the UI fold
        // the whole group into a single DccScreen (mirrors lose their
        // wl_output while copy mode is engaged and must not appear as
        // separate screens).
        QStringList monitorNames;
        const QString sourceName = uuidToMonitorName(it.value()->sourceUuid());
        if (!sourceName.isEmpty())
            monitorNames.append(sourceName);
        for (const auto &uuid : it.value()->mirrorUuids()) {
            const QString name = uuidToMonitorName(uuid);
            if (!name.isEmpty())
                monitorNames.append(name);
        }
        virtualOutputMap.insert(it.key(), monitorNames);
    }
    m_model->setVirtualOutput(virtualOutputMap);
    Q_EMIT mirroringChanged();
}

QString DisplayWorker::monitorUuid(Monitor *monitor) const
{
    if (!monitor || !m_uuidHeadMgr)
        return {};
    auto *head = m_wl_monitors.value(monitor);
    return head ? m_uuidHeadMgr->uuidForHead(head->get()) : QString();
}

Monitor *DisplayWorker::monitorFromUuid(const QString &uuid) const
{
    if (uuid.isEmpty() || !m_uuidHeadMgr)
        return nullptr;

    auto *head = m_uuidHeadMgr->headForUuid(uuid);
    if (!head)
        return nullptr;

    for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
        if (it.value()->get() == head)
            return it.key();
    }
    return nullptr;
}

OutputGroup *DisplayWorker::groupForMonitor(Monitor *monitor) const
{
    if (!monitor || !m_outputGroupMgr)
        return nullptr;

    const QString uuid = monitorUuid(monitor);
    if (uuid.isEmpty())
        return nullptr;

    const auto groups = m_outputGroupMgr->groups();
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        auto *group = it.value();
        if (group->isDissolved())
            continue;
        if (group->sourceUuid() == uuid || group->mirrorUuids().contains(uuid))
            return group;
    }
    return nullptr;
}

void DisplayWorker::removeMonitorFromGroup(Monitor *monitor)
{
    if (!monitor)
        return;

    auto *group = groupForMonitor(monitor);
    if (!group)
        return;

    const QString uuid = monitorUuid(monitor);
    const bool isSource = group->sourceUuid() == uuid;
    const auto mirrors = group->mirrorUuids();

    // Removing the source tears down the whole relationship, and removing the
    // only mirror leaves an inert source-only group that would keep claiming
    // its source; dissolve in both cases so every affected output becomes a
    // normal extension output again. Otherwise just drop this one mirror.
    if (isSource || (mirrors.size() <= 1 && mirrors.contains(uuid))) {
        dissolveGroup(group);
        return;
    }

    group->removeOutput(uuid);
    commitGroup(group);
}

bool DisplayWorker::createMirrorGroup(Monitor *source, const QList<Monitor *> &mirrors)
{
    if (!source || !m_outputGroupMgr || !m_uuidHeadMgr)
        return false;

    // The source may already head an existing group; attach new mirrors there
    // so several outputs can mirror the same source (COSMIC's many-to-one).
    auto *group = groupForMonitor(source);
    const bool reuse = group && group->sourceUuid() == monitorUuid(source);
    if (reuse) {
        for (auto *mirror : mirrors) {
            const QString uuid = monitorUuid(mirror);
            if (uuid.isEmpty()) {
                qCWarning(DdcDisplayWorker) << "Cannot add mirror: uuid not resolved for"
                                            << mirror->name();
                return false;
            }
            group->addOutput(uuid);
        }
        commitGroup(group);
        return true;
    }

    const QString sourceUuid = monitorUuid(source);
    if (sourceUuid.isEmpty()) {
        qCWarning(DdcDisplayWorker) << "Cannot create mirror group: source uuid not resolved for"
                                    << source->name();
        return false;
    }

    QStringList mirrorUuids;
    for (auto *mirror : mirrors) {
        const QString uuid = monitorUuid(mirror);
        if (uuid.isEmpty()) {
            qCWarning(DdcDisplayWorker) << "Cannot create mirror group: uuid not resolved for"
                                        << mirror->name();
            return false;
        }
        mirrorUuids.append(uuid);
    }

    group = m_outputGroupMgr->createGroup(sourceUuid);
    if (!group)
        return false;

    // Creating a group is itself an async operation: the compositor answers
    // with the initial state batch before we may add mirrors. Keep the UI
    // locked from create until the follow-up commit is applied.
    beginApply();
    QPointer<OutputGroup> groupGuard(group);
    connect(group, &OutputGroup::initialStateDone, this, [this, groupGuard, mirrorUuids]() {
        // Release the create() reference first; commitGroup() below re-takes
        // its own reference. If the group was torn down while we waited,
        // simply drop the reference without touching the dead object.
        endApply();
        if (!groupGuard)
            return;
        for (const auto &uuid : mirrorUuids)
            groupGuard->addOutput(uuid);
        commitGroup(groupGuard);
    });
    // A create that fails (or a group torn down before its initial state
    // arrives) must still release the create() reference.
    connect(group, &OutputGroup::operationFailed, this, &DisplayWorker::endApply);
    connect(group, &OutputGroup::removed, this, &DisplayWorker::endApply);

    return true;
}

QString DisplayWorker::mirroringState(Monitor *monitor) const
{
    if (!monitor)
        return QLatin1String("none");

    auto *group = groupForMonitor(monitor);
    if (!group)
        return QLatin1String("none");

    const QString uuid = monitorUuid(monitor);
    if (group->sourceUuid() == uuid)
        return QLatin1String("project");
    if (group->mirrorUuids().contains(uuid))
        return QLatin1String("mirror");
    return QLatin1String("none");
}

QString DisplayWorker::mirroringPeer(Monitor *monitor) const
{
    if (!monitor)
        return {};

    auto *group = groupForMonitor(monitor);
    if (!group)
        return {};

    const QString uuid = monitorUuid(monitor);
    if (group->mirrorUuids().contains(uuid))
        return uuidToMonitorName(group->sourceUuid());
    if (group->sourceUuid() == uuid && !group->mirrorUuids().isEmpty()) {
        // Source of a live group: report its first mirror as the "Project to"
        // peer so the UI can highlight the active Project-to target.
        return uuidToMonitorName(group->mirrorUuids().first());
    }
    return {};
}

void DisplayWorker::onBrightnessChanged(ColorControl *colorControl, double brightness)
{
    brightness = qBound(0.0, brightness / 100.0, 1.0);
    for (auto it(m_control_monitors.cbegin()); it != m_control_monitors.cend(); ++it) {
        if (it.value().control == colorControl) {
            it.key()->setBrightness(brightness);
            return;
        }
    }
}

void DisplayWorker::onOutputManagerActive()
{
    if (!m_outputMgr || !m_outputMgr->isActive()) {
        // The wlr-output-management global just went inactive (compositor
        // crash / restart). OutputManager has already destroyed its own heads
        // without emitting `finished`, so the m_wl_monitors values are
        // dangling. Drop our monitor state too: a reconnect rebuilds the list
        // from scratch instead of duplicating the stale screens.
        clearAllMonitors();
        qCCritical(DdcDisplayWorker) << "Unable to start the output manager";
        return;
    }

    m_model->setResolutionRefreshEnable(true);
    m_model->setBrightnessEnable(false);

    m_model->setColorTemperatureEnabled(true);
    m_model->setAdjustCCTmode(0);
    m_model->setColorTemperature(toColorTempPos(m_defaultMode));
    m_model->setRedshiftIsValid(true);

    connect(m_outputMgr, &OutputManager::done, this, &DisplayWorker::onWlOutputManagerDone, Qt::UniqueConnection);
}

void DisplayWorker::onTreeLandOutputManagerActive()
{
    if (!m_treelandOutputMgr || !m_treelandOutputMgr->isActive()) {
        qCCritical(DdcDisplayWorker) << "Unable to start the treeland output manager";
        return;
    }

    updateControl();
}

void DisplayWorker::onOutputGroupManagerActive()
{
    if (!m_outputGroupMgr || !m_outputGroupMgr->isActive()) {
        qCCritical(DdcDisplayWorker) << "Unable to start the output group manager";
        return;
    }

    // Push-based model: bind triggers group_added/groups_done automatically,
    // no polling or getVirtualOutputList() needed.
    connect(m_outputGroupMgr,
            &OutputGroupManager::groupAdded,
            this,
            &DisplayWorker::onGroupAdded,
            Qt::UniqueConnection);
    connect(m_outputGroupMgr,
            &OutputGroupManager::groupsDone,
            this,
            [this]() {
                updateOutputGroups();
            });
    connect(m_outputGroupMgr,
            &OutputGroupManager::groupRemoved,
            this,
            &DisplayWorker::onGroupRemoved,
            Qt::UniqueConnection);
    connect(m_outputGroupMgr,
            &OutputGroupManager::groupStateChanged,
            this,
            [this]() {
                updateOutputGroups();
            });
}

void DisplayWorker::onGroupAdded(const QString &name)
{
    Q_UNUSED(name)
    updateOutputGroups();
}

void DisplayWorker::onGroupRemoved(const QString &name)
{
    Q_UNUSED(name)
    updateOutputGroups();
}

void DisplayWorker::onUuidHeadMgrActive()
{
    if (!m_uuidHeadMgr || !m_uuidHeadMgr->isActive())
        return;

    // Retry uuid requests for all known heads now that the extension is active.
    for (auto *head : m_outputMgr->heads())
        m_uuidHeadMgr->requestUuid(head->get());
}

void DisplayWorker::onWallpaperManagerActive()
{
    if (!m_wallpaperMgr || !m_wallpaperMgr->isActive()) {
        qCCritical(DdcDisplayWorker) << "Unable to start the wallpaper manager";
        return;
    }

    updateWallpaperFromWayland();
}

void DisplayWorker::onWlOutputManagerDone()
{
    onWlMonitorListChanged();

    updatePrimaryOutput();
}

void DisplayWorker::updatePrimaryOutput()
{
    if (m_treelandOutputMgr)
        m_model->setPrimary(uuidToMonitorName(m_treelandOutputMgr->mPrimaryOutput));
}

uint32_t DisplayWorker::toColorTemp(int pos)
{
    int kelvin = pos > 50 ? (m_defaultMode - (m_defaultMode - m_tcMinValue) * (pos - 50) * 0.02) : (m_defaultMode + (m_tcMaxValue - m_defaultMode) * (50 - pos) * 0.02);
    if (kelvin < 1000)
        kelvin = 1000;
    else if (kelvin > 20000)
        kelvin = 20000;
    return static_cast<uint32_t>(kelvin);
}

int DisplayWorker::toColorTempPos(uint32_t temperature)
{
    int kelvin = static_cast<int>(temperature);
    if ((m_tcMaxValue <= m_defaultMode && kelvin >= m_defaultMode ) || (m_defaultMode <= m_tcMinValue && kelvin <= m_defaultMode)) {
        qCWarning(DdcDisplayWorker) << "Invalid color temperature range, returning mid-point";
        return 50;
    }
    int pos = kelvin >= m_defaultMode ? (m_tcMaxValue - kelvin) * 50.0 / (m_tcMaxValue - m_defaultMode) : 50 + (m_defaultMode - kelvin) * 50.0 / (m_defaultMode - m_tcMinValue);
    if (pos < 0) {
        pos = 0;
    } else if (pos > 100) {
        pos = 100;
    }
    return pos;
}
void DisplayWorker::initCTMData()
{
    QFile file(EyeProtectionConfig);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qCWarning(DdcDisplayWorker) << "Config file is not exist: " << EyeProtectionConfig;
        return;
    }
    QXmlStreamReader xml(&file);
    QVector<int> val;
    while (!xml.atEnd() && !xml.hasError()) {
        QXmlStreamReader::TokenType token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            // 获取PanelCCT和RgbGammaLut的值
            if (xml.name() == "param") {
                QString paramName = xml.attributes().value("name").toString();
                QString paramValue = xml.readElementText();
                if (paramName == "PanelCCT") {
                    val.push_back(paramValue.toInt());
                }
            }
        }
    }
    // 关闭文件
    file.close();
    if (val.isEmpty()) {
        qCWarning(DdcDisplayWorker) << "No PanelCCT param found in config:" << EyeProtectionConfig;
        return;
    }
    std::sort(val.begin(), val.end());
    m_tcMinValue = val.first();
    m_tcMaxValue = val.last();
    m_defaultMode = 4500;
}
#ifndef DCC_DISABLE_ROTATE

constexpr static int wlRotate2dcc(int wlRotate)
{
    switch (wlRotate) {
    case WL_OUTPUT_TRANSFORM_NORMAL:
        return Monitor::RotationNormal;
    case WL_OUTPUT_TRANSFORM_90:
        return Monitor::Rotation90;
    case WL_OUTPUT_TRANSFORM_180:
        return Monitor::Rotation180;
    case WL_OUTPUT_TRANSFORM_270:
        return Monitor::Rotation270;
    default:
        qWarning("dcc dont support FLIPPED");
        return 0;
    }
}

constexpr static int dccRotate2wl(int dccRotate)
{
    switch (dccRotate) {
    case Monitor::RotationNormal:
        return WL_OUTPUT_TRANSFORM_NORMAL;
    case Monitor::Rotation90:
        return WL_OUTPUT_TRANSFORM_90;
    case Monitor::Rotation180:
        return WL_OUTPUT_TRANSFORM_180;
    case Monitor::Rotation270:
        return WL_OUTPUT_TRANSFORM_270;
    default:
        qWarning("unkone dccRotate, feedback to normal");
        return WL_OUTPUT_TRANSFORM_NORMAL;
    }
}

void DisplayWorker::setMonitorRotate(Monitor *mon, const quint16 rotate)
{
    m_model->setmodeChanging(true);
    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg)
            return;

        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (!it.key()->enable()) {
                opCfg->disableHead(it.value());
                continue;
            }
            auto *cfgHead = opCfg->enableHead(it.value());
            if (it.key() == mon) {
                cfgHead->setTransform(dccRotate2wl(rotate));
            }
        }
        applyConfiguration(opCfg);
    }
}
#endif

void DisplayWorker::setPrimary(const QString &name)
{
    {
        if (m_treelandOutputMgr) {
            // Resolve the monitor name to an OutputHead, then to a uuid.
            struct zwlr_output_head_v1 *head = nullptr;
            for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
                if (it.key()->name() == name) {
                    head = it.value()->get();
                    break;
                }
            }
            if (!head) {
                qCWarning(DdcDisplayWorker) << "cannot set primary output: no head found for" << name;
                return;
            }
            QString uuid = m_uuidHeadMgr ? m_uuidHeadMgr->uuidForHead(head) : QString();
            if (uuid.isEmpty()) {
                // uuid not yet received; defer until uuidChanged fires.
                m_pendingPrimaryName = name;
                qCWarning(DdcDisplayWorker) << "deferring set primary output: uuid not ready for" << name;
                return;
            }
            m_pendingPrimaryName.clear();
            m_treelandOutputMgr->setPrimaryOutput(uuid);
        }
    }
}

void DisplayWorker::setMonitorEnable(Monitor *monitor, const bool enable)
{
    if (!monitor)
        return;

    // Guard: the last enabled output cannot be disabled. Only the source (or
    // a lone extension) output keeps the desktop alive; mirrors never count.
    if (!enable) {
        int enabledCount = 0;
        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (it.key()->enable())
                ++enabledCount;
        }
        if (enabledCount <= 1 && monitor->enable()) {
            qCWarning(DdcDisplayWorker) << "refusing to disable last enabled output"
                                        << monitor->name();
            return;
        }
    }

    if (enable) {
        // Re-enabling a mirror pulls it out of copy mode first, matching
        // COSMIC's Mirroring::Disable semantics.
        removeMonitorFromGroup(monitor);
    }

    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg)
            return;

        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (it.key() == monitor) {
                if (enable) {
                    auto *cfgHead = opCfg->enableHead(it.value());
                    OutputMode *preferMode = nullptr;
                    for (auto *mode : it.value()->property(OutputHead::Modes).value<QList<OutputMode *>>()) {
                        preferMode = mode;
                        if (mode->isPreferred())
                            break;
                    }
                    cfgHead->setMode(preferMode);
                } else {
                    opCfg->disableHead(it.value());
                }
            } else {
                if (!it.key()->enable()) {
                    opCfg->disableHead(it.value());
                } else {
                    opCfg->enableHead(it.value());
                }
            }
        }
        applyConfiguration(opCfg);
    }
}

void DisplayWorker::applyChanges()
{
    // Treeland applies every change immediately; the debounce+save timer was
    // only needed for the X11 daemon backend.
}

void DisplayWorker::setColorTemperatureEnabled(bool enabled)
{
    {
        uint32_t temp = enabled ? toColorTemp(m_model->colorTemperature()) : toColorTemp(m_defaultMode);
        for (auto it(m_control_monitors.cbegin()); it != m_control_monitors.cend(); ++it) {
            if (it.value().control)
                it.value().control->setColorTemperature(temp);
        }
    }
}

void DisplayWorker::setColorTemperature(int pos)
{
    {
        uint32_t temp = toColorTemp(pos);
        for (auto it(m_control_monitors.cbegin()); it != m_control_monitors.cend(); ++it) {
            if (it.value().control) {
                it.value().control->setColorTemperature(temp);
            }
        }
    }
}

void DisplayWorker::SetMethodAdjustCCT(int mode)
{
    qCDebug(DdcDisplayWorker) << "==treeland==" << "SetMethodAdjustCCT:" << mode;
}

void DisplayWorker::setCustomColorTempTimePeriod(const QString &timePeriod)
{
    // TODO: Treeland has no equivalent to the daemon's custom CCT schedule.
    Q_UNUSED(timePeriod)
}

void DisplayWorker::setCurrentFillMode(Monitor *mon, const QString fillMode)
{
    // TODO: support treeland fill mode
    Q_UNUSED(mon)
    Q_UNUSED(fillMode)
}

void DisplayWorker::setMonitorResolution(Monitor *mon, const int mode)
{
    m_model->setmodeChanging(true);
    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg)
            return;

        auto res = mon->getResolutionById(mode);
        if (!res.has_value())
            return;

        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (!it.key()->enable()) {
                opCfg->disableHead(it.value());
                continue;
            }
            auto *cfgHead = opCfg->enableHead(it.value());
            if (it.key() == mon) {
                for (auto *mode : it.value()->property(OutputHead::Modes).value<QList<OutputMode *>>()) {
                    if (mode->size().width() == res.value().width() && mode->size().height() == res.value().height() && qFuzzyCompare(mode->refreshRate() * 0.001, res.value().rate())) {
                        cfgHead->setMode(mode);
                        break;
                    }
                }
            }
        }
        applyConfiguration(opCfg);
    }
}

void DisplayWorker::setMonitorBrightness(Monitor *mon, const double brightness)
{
    if (!mon || !qIsFinite(brightness))
        return;
    const double boundedBrightness = qBound(m_model->minimumBrightnessScale(), brightness, 1.0);
    {
#if GAMMA_SUPPORT
        auto *gammaEffect = m_wl_gammaEffects->value(mon);
        auto *gammaConfig = m_wl_gammaConfig->value(mon);
        gammaConfig->brightness = boundedBrightness;
        gammaEffect->setConfiguration(*gammaConfig);
#else
        for (auto it(m_control_monitors.cbegin()); it != m_control_monitors.cend(); ++it) {
            if (it.key() == mon) {
                if (it.value().control)
                    it.value().control->setBrightness(boundedBrightness * 100.0);
                break;
            }
        }
#endif
    }
}

void DisplayWorker::updateMonitorPosition(const QHash<Monitor *, QPair<int, int>> &monitorPosition)
{
    for (auto it(monitorPosition.cbegin()); it != monitorPosition.cend(); ++it) {
        it.key()->setX(it.value().first);
        it.key()->setY(it.value().second);
    }
}

void DisplayWorker::setMonitorPosition(const QHash<Monitor *, QPair<int, int>> monitorPosition)
{
    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg) {
            return;
        }
        for (auto it(monitorPosition.cbegin()); it != monitorPosition.cend(); ++it) {
            auto *head = m_wl_monitors.value(it.key());
            Q_ASSERT(head);
            if (!it.key()->enable()) {
                opCfg->disableHead(head);
                continue;
            }
            auto *cfgHead = opCfg->enableHead(head);
            cfgHead->setPosition({ it.value().first, it.value().second });
        }
        applyConfiguration(opCfg);
    }
}

void DisplayWorker::setUiScale(const double value)
{
    qCDebug(DdcDisplayWorker) << "set display scale:" << value;
    double rv = value;
    if (rv < 0)
        rv = m_model->uiScale();

    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg) {
            return;
        }
        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (!it.key()->enable()) {
                opCfg->disableHead(it.value());
                continue;
            }
            auto *cfgHead = opCfg->enableHead(it.value());
            cfgHead->setScale(rv);
        }
        connect(opCfg, &OutputConfiguration::succeeded, this, [this, rv]() {
            m_model->setUIScale(rv);
        });
        applyConfiguration(opCfg);
    }
}

void DisplayWorker::setIndividualScaling(Monitor *m, const double scaling)
{
    if (!m || scaling < 1.0) {
        return;
    }

    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg) {
            return;
        }
        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (!it.key()->enable()) {
                opCfg->disableHead(it.value());
                continue;
            }
            auto *cfgHead = opCfg->enableHead(it.value());
            if (it.key() == m) {
                cfgHead->setScale(scaling);
            }
        }
        applyConfiguration(opCfg);
    }
}

static inline Resolution createResolutionFromMode(OutputMode *mode)
{
    static int idcount = 0;
    Resolution res;
    if (!mode) {
        res.m_id = 0;
        return res;
    }
    res.m_id = ++idcount;
    res.m_width = mode->size().width();
    res.m_height = mode->size().height();
    res.m_rate = mode->refreshRate() * 0.001;
    return res;
}

void DisplayWorker::wlMonitorAdded(OutputHead *head)
{
    Monitor *mon = new Monitor(this);

    connect(head, &OutputHead::finished, this, [head, this]() {
        wlMonitorRemoved(head);
    });

    connect(head, &OutputHead::changed, mon, [this, mon, head](OutputHead::Property type) {
        switch (type) {
        case OutputHead::Name:
            mon->setName(head->property(OutputHead::Name).toString());
            break;
        case OutputHead::PhysicalSize: {
            auto physicalSize = head->property(OutputHead::PhysicalSize).toSize();
            mon->setMmWidth(physicalSize.width());
            mon->setMmHeight(physicalSize.height());
            break;
        }
        case OutputHead::Modes: {
            ResolutionList resolutionList;
            for (auto *mode : head->property(OutputHead::Modes).value<QList<OutputMode *>>()) {
                Resolution res = createResolutionFromMode(mode);
                resolutionList << res;
                if (mode->isPreferred()) {
                    mon->setBestMode(res);
                }
            }
            mon->setModeList(resolutionList);
            break;
        }
        case OutputHead::CurrentMode: {
            Resolution currentRes = createResolutionFromMode(head->property(OutputHead::CurrentMode).value<OutputMode *>());
            mon->setCurrentMode(currentRes);
            mon->setW(currentRes.width());
            mon->setH(currentRes.height());

            ResolutionList resolutionList;
            for (auto *mode : head->property(OutputHead::Modes).value<QList<OutputMode *>>()) {
                resolutionList << createResolutionFromMode(mode);
            }
            mon->setModeList(resolutionList);
            break;
        }
        case OutputHead::Position:
            mon->setX(head->property(OutputHead::Position).toPoint().x());
            mon->setY(head->property(OutputHead::Position).toPoint().y());
            break;
        case OutputHead::Transform:
            mon->setRotate(wlRotate2dcc(head->property(OutputHead::Transform).toInt()));
            break;
        case OutputHead::Scale:
            mon->setScale(head->property(OutputHead::Scale).toFloat());
            break;
        case OutputHead::Enabled:
            mon->setMonitorEnable(head->property(OutputHead::Enabled).toBool());
            break;
        case OutputHead::Make:
            mon->setManufacturer(head->property(OutputHead::Make).toString());
            break;
        case OutputHead::Model:
            mon->setModel(head->property(OutputHead::Model).toString());
            break;
        case OutputHead::Description:
        case OutputHead::SerialNumber:
            // Not handle
        default:
            break;
        }
    });

    // TODO: where to get UI Scale for model
    m_model->setUIScale(head->property(OutputHead::Scale).toFloat());
    mon->setScale(head->property(OutputHead::Scale).toFloat());

    // NOTE: we need to have a unique name to distinguish each monitor
    mon->setName(head->property(OutputHead::Name).toString());
    mon->setManufacturer(head->property(OutputHead::Make).toString());
    mon->setModel(head->property(OutputHead::Model).toString());
    mon->setMonitorEnable(head->property(OutputHead::Enabled).toBool());
    mon->setCanBrightness(true);

    mon->setX(head->property(OutputHead::Position).toPoint().x());
    mon->setY(head->property(OutputHead::Position).toPoint().y());

    mon->setRotateList({ Monitor::RotationNormal, Monitor::Rotation90, Monitor::Rotation180, Monitor::Rotation270 });
    mon->setRotate(wlRotate2dcc(head->property(OutputHead::Transform).toInt()));

    Resolution currentRes = createResolutionFromMode(head->property(OutputHead::CurrentMode).value<OutputMode *>());
    if (currentRes.id() != 0) { // 0 is invalid
        mon->setCurrentMode(currentRes);
        mon->setW(currentRes.width());
        mon->setH(currentRes.height());
    }

    ResolutionList resolutionList;
    for (auto *mode : head->property(OutputHead::Modes).value<QList<OutputMode *>>()) {
        Resolution res = createResolutionFromMode(mode);
        resolutionList << res;
        if (mode->isPreferred()) {
            mon->setBestMode(res);
        }
    }
    mon->setModeList(resolutionList);

    if (m_model->isRefreshRateEnable() == false) {
        for (auto resolutionModel : mon->modeList()) {
            if (qFuzzyCompare(resolutionModel.rate(), 0.0) == false) {
                m_model->setRefreshRateEnable(true);
            }
        }
    }

    auto physicalSize = head->property(OutputHead::PhysicalSize).toSize();
    mon->setMmWidth(physicalSize.width());
    mon->setMmHeight(physicalSize.height());

    m_model->monitorAdded(mon);
    m_wl_monitors.insert(mon, head);
    updateControl();

#if GAMMA_SUPPORT
    auto *gammaMgr = m_reg->gammaControlManager();
    auto *gammaEffect = new DFL::GammaEffects(gammaMgr->getGammaControl(op->get()));
    auto *effectsConfig = new DFL::GammaEffectsConfig;
    effectsConfig->mode = 0x8EC945;
    effectsConfig->gamma = 0.5;
    effectsConfig->brightness = 0.3;
    effectsConfig->minTemp = 4000;
    effectsConfig->maxTemp = 6500;
    effectsConfig->temperature = 6500;
    effectsConfig->latitude = 0; // How to get
    effectsConfig->longitude = 0;
    effectsConfig->sunrise = QTime(6, 30, 0);
    effectsConfig->sunset = QTime(18, 30, 0);
    effectsConfig->whitepoint = { 0, 0, 0 };

    // gammaEffect->setConfiguration(config);
    m_wl_gammaEffects->insert(mon, gammaEffect);
    m_wl_gammaConfig->insert(mon, effectsConfig);
#endif
}

void DisplayWorker::wlMonitorRemoved(OutputHead *head)
{
    Monitor *monitor = nullptr;
    for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
        if (it.value() == head) {
            monitor = it.key();
            break;
        }
    }
    if (!monitor) {
        return;
    }

    m_model->monitorRemoved(monitor);

#if GAMMA_SUPPORT
    // delete m_wl_gammaConfig[monitor];
    // delete m_wl_gammaEffects[monitor];
#endif
    if (m_uuidHeadMgr)
        m_uuidHeadMgr->removeHead(head->get());
    head->deleteLater();

    m_wl_monitors.remove(monitor);
    const auto controlContext = m_control_monitors.take(monitor);
    if (controlContext.control)
        controlContext.control->deleteLater();

    monitor->deleteLater();
}

void DisplayWorker::clearAllMonitors()
{
    // The OutputManager already destroyed its OutputHead objects (clearHeads
    // calls qDeleteAll without emitting finished), so we must not touch them
    // here — only drop our own per-monitor state and the model's list.
    const auto monitors = m_wl_monitors.keys();
    m_wl_monitors.clear();

    for (auto *monitor : monitors) {
        if (!monitor)
            continue;
        m_model->monitorRemoved(monitor);

        const auto controlContext = m_control_monitors.take(monitor);
        if (controlContext.control)
            controlContext.control->deleteLater();

        monitor->deleteLater();
    }
}

void DisplayWorker::screenAdded(QScreen *screen)
{
    if (!screen)
        return;

    auto *output = wlOutputFromQScreen(screen);
    if (!output) {
        // Qt creates a placeholder screen when the compositor has no output
        return;
    }

    m_screen_outputs.insert(screen, output);

    ensureWallpaperContext(screen);
    updateControl();
}

void DisplayWorker::screenRemoved(QScreen *screen)
{
    auto *output = m_screen_outputs.take(screen);
    if (!output)
        return;

    // Control contexts are cleaned up in wlMonitorRemoved(); wallpaper uses
    // wl_output addressing and must be released before Qt destroys the proxy.
    if (m_wallpaperMgr)
        m_wallpaperMgr->removeWallpaper(output);
}

void DisplayWorker::updateControl()
{
    if (!m_treelandOutputMgr || !m_treelandOutputMgr->isActive())
        return;

    for (auto monIt(m_wl_monitors.cbegin()); monIt != m_wl_monitors.cend(); ++monIt) {
        auto *head = monIt.value()->get();
        QString uuid = m_uuidHeadMgr ? m_uuidHeadMgr->uuidForHead(head) : QString();
        if (uuid.isEmpty())
            continue;

        if (!m_control_monitors.contains(monIt.key())) {
            auto *control = m_treelandOutputMgr->getPictureControl(uuid);
            if (control) {
                Monitor *monitor = monIt.key();
                connect(control, &ColorControl::brightnessChanged, this, [this, control](double brightness) {
                    onBrightnessChanged(control, brightness);
                });
                connect(control, &ColorControl::colorTemperatureChanged, this, [this](uint32_t temperature) {
                    m_model->setColorTemperature(toColorTempPos(temperature));
                });
                connect(control, &ColorControl::result, this, [this, monitor](uint32_t result) {
                    if (result == 3) { // invalid_output — terminal state
                        auto ctx = m_control_monitors.take(monitor);
                        if (ctx.control)
                            ctx.control->deleteLater();
                    }
                });
                m_control_monitors.insert(monIt.key(), { control });
            }
        }
    }
}

void DisplayWorker::onUuidChanged()
{
    updateControl();
    // The initial primary output can arrive before the head UUIDs.
    updatePrimaryOutput();

    if (!m_pendingPrimaryName.isEmpty())
        setPrimary(m_pendingPrimaryName);
}

QString DisplayWorker::uuidToMonitorName(const QString &uuid) const
{
    if (uuid.isEmpty() || !m_uuidHeadMgr)
        return {};

    auto *head = m_uuidHeadMgr->headForUuid(uuid);
    if (!head)
        return {};

    for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
        if (it.value()->get() == head)
            return it.key()->name();
    }
    return {};
}

void DisplayWorker::setAmbientLightAdjustBrightness(bool able)
{
    // TODO: Treeland has no ambient-light brightness adjustment API yet.
    Q_UNUSED(able)
}

void DisplayWorker::setAutoBacklightEnabled(const bool value)
{
    // TODO: Treeland has no auto-brightness API yet.
    Q_UNUSED(value)
}

void DisplayWorker::setTouchScreenAssociation(const QString &monitor, const QString &touchscreenUUID)
{
    // TODO: Treeland has no touchscreen association API yet.
    Q_UNUSED(monitor)
    Q_UNUSED(touchscreenUUID)
}

void DisplayWorker::setMonitorResolutionBySize(Monitor *mon, const int width, const int height)
{
    m_model->setmodeChanging(true);
    {
        auto *opCfg = m_outputMgr ? m_outputMgr->createConfiguration() : nullptr;
        if (!opCfg)
            return;

        for (auto it(m_wl_monitors.cbegin()); it != m_wl_monitors.cend(); ++it) {
            if (!it.key()->enable()) {
                opCfg->disableHead(it.value());
                continue;
            }
            auto *cfgHead = opCfg->enableHead(it.value());
            if (it.key() == mon)
                cfgHead->setCustomMode({ width, height }, mon->currentMode().rate());
        }
        applyConfiguration(opCfg);
    }
}

void DisplayWorker::setConcatScreenMode(bool enable)
{
    // TODO: Treeland uses output groups (merge mode) instead of the X11 concat screen.
    Q_UNUSED(enable)
}

void DisplayWorker::updateConcatScreenMode()
{
    // TODO: Treeland uses output groups (merge mode) instead of the X11 concat screen.
}

QString DisplayWorker::resolveVideoThumbnail(const QString &videoPath, Monitor *monitor)
{
    QDir liveDir(SysLiveWallpaperDir);
    if (liveDir.exists()) {
        QFile metaFile(liveDir.absoluteFilePath("metadata.json"));
        if (metaFile.open(QIODevice::ReadOnly)) {
            QJsonParseError parseErr;
            QJsonDocument doc = QJsonDocument::fromJson(metaFile.readAll(), &parseErr);
            metaFile.close();
            if (parseErr.error != QJsonParseError::NoError || !doc.isArray()) {
                qCWarning(DdcDisplayWorker) << "metadata.json parse error:" << parseErr.errorString();
            } else {
                for (const auto &entry : doc.array()) {
                    QJsonObject obj = entry.toObject();
                    QString videoAbsPath = liveDir.absoluteFilePath(obj.value("path").toString());
                    if (videoAbsPath == videoPath) {
                        QString thumbnailRel = obj.value("thumbnail").toString();
                        if (!thumbnailRel.isEmpty()) {
                            QString thumbAbsPath = liveDir.absoluteFilePath(thumbnailRel);
                            if (QFile::exists(thumbAbsPath)) {
                                return thumbAbsPath;
                            }
                        }
                        break;
                    }
                }
            }
        }
    }

    const QString cachePath = DccWallpaperThumbnail::cachePath(videoPath);

    if (QFile::exists(cachePath)) {
        return cachePath;
    }

    if (m_videoWallpaperMonitors.contains(videoPath)) {
        m_videoWallpaperMonitors[videoPath].append(monitor);
        return videoPath;
    }

    m_videoWallpaperMonitors[videoPath] = { monitor };

    QPointer<DisplayWorker> guard(this);
    (void)QtConcurrent::run([guard, videoPath]() {
        const QString thumbnailPath = DccWallpaperThumbnail::generate(videoPath);
        if (guard)
            Q_EMIT guard->videoThumbnailReady(videoPath, thumbnailPath);
    });

    return videoPath;
}
