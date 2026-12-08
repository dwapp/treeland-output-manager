// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TreelandOutputUuidHead.h"

#include "DisplayWaylandLogging.h"

#include <QDebug>

#include "wayland-treeland-output-uuid-unstable-v1-client-protocol.h"
#include "wayland-treeland-output-uuid-head-unstable-v1-client-protocol.h"

// ── TreelandOutputUuid ───────────────────────────────────────

TreelandOutputUuid::TreelandOutputUuid(::treeland_output_uuid_v1 *obj, struct zwlr_output_head_v1 *head, QObject *parent)
    : QObject(parent)
    , QtWayland::treeland_output_uuid_v1(obj)
    , m_head(head)
{
}

TreelandOutputUuid::~TreelandOutputUuid()
{
    destroy();
}

void TreelandOutputUuid::treeland_output_uuid_v1_uuid(const QString &uuid)
{
    if (m_reported)
        return;
    m_reported = true;

    qCDebug(DccDisplayWayland) << "TreelandOutputUuid::uuid received" << uuid << "for head" << m_head;
    Q_EMIT uuidReceived(m_head, uuid);

    // The uuid event is sent exactly once; the wrapper has served its purpose.
    deleteLater();
}

// ── TreelandOutputUuidHead ───────────────────────────────────

TreelandOutputUuidHead::TreelandOutputUuidHead(QObject *parent)
    : QWaylandClientExtensionTemplate<TreelandOutputUuidHead>(treeland_output_uuid_head_manager_v1_interface.version)
{
    setParent(parent);
    connect(this, &TreelandOutputUuidHead::activeChanged, this, &TreelandOutputUuidHead::onActiveChanged);
}

TreelandOutputUuidHead::~TreelandOutputUuidHead()
{
    if (isInitialized())
        QtWayland::treeland_output_uuid_head_manager_v1::destroy();
}

void TreelandOutputUuidHead::requestUuid(struct zwlr_output_head_v1 *head)
{
    if (!head)
        return;

    // Avoid requesting twice for the same head while a request is in flight
    // or the uuid has already been resolved.
    if (m_uuidObjects.contains(head) || m_headToUuid.contains(head))
        return;

    // Extension not yet active: defer the request until activeChanged fires.
    if (!isActive()) {
        m_pendingHeads.insert(head);
        return;
    }

    m_pendingHeads.remove(head);

    auto *uuid = get_uuid(head);
    if (!uuid)
        return;

    auto *wrapper = new TreelandOutputUuid(uuid, head, this);
    m_uuidObjects.insert(head, wrapper);
    connect(wrapper, &TreelandOutputUuid::uuidReceived, this, &TreelandOutputUuidHead::onUuidReceived);
}

QString TreelandOutputUuidHead::uuidForHead(struct zwlr_output_head_v1 *head) const
{
    return m_headToUuid.value(head);
}

struct zwlr_output_head_v1 *TreelandOutputUuidHead::headForUuid(const QString &uuid) const
{
    return m_uuidToHead.value(uuid, nullptr);
}

void TreelandOutputUuidHead::removeHead(struct zwlr_output_head_v1 *head)
{
    m_pendingHeads.remove(head);

    QString uuid = m_headToUuid.take(head);
    if (!uuid.isEmpty())
        m_uuidToHead.remove(uuid);

    auto it = m_uuidObjects.find(head);
    if (it != m_uuidObjects.end()) {
        delete it.value();
        m_uuidObjects.erase(it);
    }
}

void TreelandOutputUuidHead::onActiveChanged()
{
    if (!isActive()) {
        // Compositor crashed / global removed: every head↔uuid mapping points
        // at a dead zwlr_output_head_v1. Drop them all so a reconnect starts
        // from a clean slate instead of matching stale heads against fresh
        // ones (which would keep duplicate screens alive).
        qDeleteAll(m_uuidObjects);
        m_uuidObjects.clear();
        m_headToUuid.clear();
        m_uuidToHead.clear();
        m_pendingHeads.clear();
        return;
    }

    // Retry all heads that were requested while the extension was inactive.
    auto pending = m_pendingHeads;
    m_pendingHeads.clear();
    for (auto *head : pending)
        requestUuid(head);
}

void TreelandOutputUuidHead::onUuidReceived(struct zwlr_output_head_v1 *head, const QString &uuid)
{
    // The wrapper destroys itself after reporting the uuid; drop our reference
    // so m_uuidObjects never holds a dangling pointer.
    m_uuidObjects.remove(head);

    QString oldUuid = m_headToUuid.value(head);
    if (!oldUuid.isEmpty())
        m_uuidToHead.remove(oldUuid);

    m_headToUuid.insert(head, uuid);
    m_uuidToHead.insert(uuid, head);

    qCDebug(DccDisplayWayland) << "TreelandOutputUuidHead: head" << head << "→ uuid" << uuid;
    Q_EMIT uuidChanged(head, uuid);
}
