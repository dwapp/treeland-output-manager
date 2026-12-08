//SPDX-FileCopyrightText: 2018 - 2026 UnionTech Software Technology Co., Ltd.
//
//SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DISPLAYWORKER_H
#define DISPLAYWORKER_H

#include "monitor.h"

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>

#define GAMMA_SUPPORT false
/*
 * Disable gamma support for treeland now
 * We can't keep GammaTable when dde-control-center close
 * We need write a daemon in future
 */

struct wl_output;

class QScreen;

class OutputHead;
class OutputGroup;
class OutputConfiguration;
class OutputManager;
class TreeLandOutputManager;
class TreelandOutputUuidHead;
class OutputGroupManager;
class WallpaperManager;
class ColorControl;

namespace dccV25 {
class DisplayModel;
class DisplayWorker : public QObject
{
    Q_OBJECT

public:
    explicit DisplayWorker(DisplayModel *model, QObject *parent = nullptr, bool isSync = false);
    ~DisplayWorker() override;

    void active();

    DisplayModel *model() const;

    // Per-screen mirroring state exposed to the UI:
    //   "none"    - this output neither mirrors nor is mirrored;
    //   "mirror"  - this output mirrors `mirroringPeer()`;
    //   "project" - some output(s) mirror this output.
    QString mirroringState(Monitor *monitor) const;
    QString mirroringPeer(Monitor *monitor) const;

    // True while at least one async output configuration / mirror-group
    // commit is in flight (from commit until the compositor answers).
    bool applying() const { return m_applying > 0; }

public Q_SLOTS:
    void saveChanges();
    void setPrimary(const QString &name);
    void setMonitorEnable(Monitor *monitor, const bool enable);
    void setMonitorMirroring(Monitor *monitor, const QString &mode, const QString &otherName);
    void applyChanges();
    void setColorTemperatureEnabled(bool enabled);
    void setColorTemperature(int pos);
    void SetMethodAdjustCCT(int mode);
    void setCustomColorTempTimePeriod(const QString &timePeriod);
#ifndef DCC_DISABLE_ROTATE
    void setMonitorRotate(Monitor *mon, const quint16 rotate);
#endif
    void setMonitorResolution(Monitor *mon, const int mode);
    void setMonitorBrightness(Monitor *mon, const double brightness);
    void updateMonitorPosition(const QHash<Monitor *, QPair<int, int>> &monitorPosition);
    void setMonitorPosition(const QHash<Monitor *, QPair<int, int> > monitorPosition);
    void setUiScale(const double value);
    void setIndividualScaling(Monitor *m, const double scaling);
    void setTouchScreenAssociation(const QString &monitor, const QString &touchscreenUUID);
    void setMonitorResolutionBySize(Monitor *mon, const int width, const int height);
    void setAmbientLightAdjustBrightness(bool);
    void setCurrentFillMode(Monitor *mon, const QString fillMode);
    void setAutoBacklightEnabled(const bool value);

    void setConcatScreenMode(bool enable);
    void updateConcatScreenMode();

private Q_SLOTS:

    // for wlroots-based compositors
    void onOutputManagerActive();
    void onTreeLandOutputManagerActive();
    void onOutputGroupManagerActive();
    void onWallpaperManagerActive();
    void onUuidHeadMgrActive();
    void onGroupAdded(const QString &name);
    void onGroupRemoved(const QString &name);
    void onWlOutputManagerDone();
    void onWlMonitorListChanged();
    void updateWallpaperFromWayland();
    void ensureWallpaperContext(QScreen *screen);
    void onWallpaperChanged(const QString &fileSource, uint32_t sourceType, uint32_t role);
    void updateOutputGroups();

    void onBrightnessChanged(ColorControl *colorControl, double brightness);
    void initTreeland();
    void onUuidChanged();

private:
    // for wlroots-based compositors
    void wlMonitorAdded(OutputHead *head);
    void wlMonitorRemoved(OutputHead *head);
    // Tears down every known monitor + control context without touching the
    // (already invalid) OutputHead objects. Used when the compositor crashes
    // and the wlr-output-management global goes inactive, so that a later
    // reconnect rebuilds the screen list from scratch instead of duplicating
    // the stale monitors.
    void clearAllMonitors();

    void screenAdded(QScreen *screen);
    void screenRemoved(QScreen *screen);

    void updateControl();
    void updatePrimaryOutput();
    QString uuidToMonitorName(const QString &uuid) const;

    QString monitorUuid(Monitor *monitor) const;
    Monitor *monitorFromName(const QString &name) const;
    Monitor *monitorFromUuid(const QString &uuid) const;
    OutputGroup *groupForMonitor(Monitor *monitor) const;
    void removeMonitorFromGroup(Monitor *monitor);
    bool createMirrorGroup(Monitor *source, const QList<Monitor *> &mirrors);

    // Track the applying state around every async compositor commit.
    void beginApply();
    void endApply();
    void onApplyTimeout();
    void applyConfiguration(OutputConfiguration *opCfg);
    void commitGroup(OutputGroup *group);
    void dissolveGroup(OutputGroup *group);

    uint32_t toColorTemp(int pos);
    int toColorTempPos(uint32_t kelvin);
    // task 264375
    void initCTMData();

    QString resolveVideoThumbnail(const QString &videoPath, Monitor *monitor);

Q_SIGNALS:
    void requestUpdateModeList();
    void videoThumbnailReady(const QString &videoPath, const QString &thumbnailPath);
    // Emitted whenever output groups change, so screens can refresh their
    // per-screen mirroring state.
    void mirroringChanged();
    void applyingChanged(bool applying);

private:
    struct ColorControlContext
    {
        ColorControl *control = nullptr;
    };

    DisplayModel *m_model;

    // for wlroots-based compositors
    OutputManager *m_outputMgr { nullptr };
    TreeLandOutputManager *m_treelandOutputMgr { nullptr };
    TreelandOutputUuidHead *m_uuidHeadMgr { nullptr };
    OutputGroupManager *m_outputGroupMgr { nullptr };
    WallpaperManager *m_wallpaperMgr { nullptr };
    // wl_output proxy owned by each Qt platform screen, cached so that it is
    // still reachable while handling QGuiApplication::screenRemoved
    QHash<QScreen *, wl_output *> m_screen_outputs;
    QMap<Monitor *, OutputHead *> m_wl_monitors;
    QMap<Monitor *, ColorControlContext> m_control_monitors;
    QString m_pendingPrimaryName;
#if GAMMA_SUPPORT
    QMap<Monitor *, DFL::GammaEffects *> *m_wl_gammaEffects;
    QMap<Monitor *, DFL::GammaEffectsConfig *> *m_wl_gammaConfig;
#endif

    int m_tcMaxValue;
    int m_tcMinValue;
    int m_defaultMode;
    int m_applying { 0 };
    // Guards against a compositor that never answers a commit/dissolve:
    // forces the applying state back to false so the UI can never lock up.
    QTimer m_applyTimeoutTimer;
    QMap<QString, QList<QPointer<Monitor>>> m_videoWallpaperMonitors;
};
}

#endif // DISPLAYWORKER_H
