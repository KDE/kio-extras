/*
    This file is part of the MTP KIOD module, part of the KDE project.

    SPDX-FileCopyrightText: 2026 Tomasz Bojanowski <tomasz@bojanowski.me>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef MTPOPENPOLICY_P_H
#define MTPOPENPOLICY_P_H

#include <algorithm>
#include <chrono>
#include <functional>

#include <QHash>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace KMTP
{
/**
 * Decides when attached devices get opened. Devices are known by their UDI only, so this can be tested without any.
 */
class OpenPolicy
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    /// A device that is back within this time after it was removed is not gone, e.g. when access was allowed on it.
    static constexpr std::chrono::seconds returnTime{5};

    explicit OpenPolicy(const std::function<TimePoint()> &now = std::chrono::steady_clock::now)
        : m_now(now)
    {
    }

    /**
     * Calls @p openDevice for every attached device that is neither open nor waiting after a failed attempt.
     *
     * A failed attempt is not free: it leaks a file descriptor in libmtp up to at least 1.1.22 and it can block for
     * seconds. The wait before the next one therefore grows, and it starts when the attempt ends.
     */
    void openDevices(const QStringList &attachedUdis, const QStringList &openUdis, const std::function<bool(const QString &udi)> &openDevice)
    {
        for (const QString &udi : attachedUdis) {
            if (openUdis.contains(udi) || isWaiting(udi)) {
                continue;
            }

            if (openDevice(udi)) {
                m_retries.remove(udi);
            } else {
                Retry &retry = m_retries[udi];
                retry.wait = std::clamp(retry.wait * 2, shortestWait, longestWait);
                retry.expiration = m_now() + retry.wait;
            }
        }
    }

    /**
     * To be called for every removed device. It can be opened without a wait when it is plugged in again.
     *
     * @param url the URL of the device, empty if it was not open
     */
    void deviceRemoved(const QString &udi, const QUrl &url)
    {
        m_retries.remove(udi);
        if (url.isEmpty()) {
            m_removed.remove(udi);
        } else {
            m_removed.insert(udi, {url, m_now()});
        }
    }

    /// The URL of a device that was open and is back within returnTime, otherwise empty. Given only once.
    QUrl takeReturnedUrl(const QString &udi)
    {
        const Removed removed = m_removed.take(udi);
        return m_now() - removed.removalTime < returnTime ? removed.url : QUrl();
    }

    /// Whether the device is gone. One that is attached and not open is not: it gets opened on the next access.
    static bool isGone(const QString &udi, const QStringList &attached)
    {
        return !attached.contains(udi);
    }

private:
    struct Retry {
        std::chrono::seconds wait{0};
        TimePoint expiration;
    };

    struct Removed {
        QUrl url;
        TimePoint removalTime;
    };

    static constexpr std::chrono::seconds shortestWait{10};
    static constexpr std::chrono::seconds longestWait{60};

    bool isWaiting(const QString &udi) const
    {
        const auto it = m_retries.constFind(udi);
        return it != m_retries.constEnd() && m_now() < it->expiration;
    }

    std::function<TimePoint()> m_now;
    QHash<QString, Retry> m_retries;
    QHash<QString, Removed> m_removed;
};
}

#endif // MTPOPENPOLICY_P_H
