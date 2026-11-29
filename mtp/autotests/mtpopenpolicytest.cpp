/*
    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
    SPDX-FileCopyrightText: 2026 Tomasz Bojanowski <tomasz@bojanowski.me>
*/

#include "../kiod_module/mtpopenpolicy_p.h"

#include <QTest>

using namespace std::chrono_literals;

class MtpOpenPolicyTest : public QObject
{
    Q_OBJECT

private:
    const QString m_watch = QStringLiteral("/org/kde/solid/udev/watch");
    const QString m_phone = QStringLiteral("/org/kde/solid/udev/phone");
    const QUrl m_watchUrl = QUrl(QStringLiteral("mtp:/Watch"));

    KMTP::OpenPolicy::TimePoint m_now;
    KMTP::OpenPolicy m_policy;
    // The devices that cannot be opened, and how long every attempt takes
    QStringList m_busy;
    std::chrono::milliseconds m_attemptDuration = 0ms;

    // One access through KIO; returns the devices the policy tried to open
    QStringList access(const QStringList &attached, const QStringList &open = {})
    {
        QStringList tried;
        m_policy.openDevices(attached, open, [this, &tried](const QString &udi) {
            tried.append(udi);
            m_now += m_attemptDuration;
            return !m_busy.contains(udi);
        });
        return tried;
    }

private Q_SLOTS:
    void init()
    {
        m_now = {};
        m_policy = KMTP::OpenPolicy([this] {
            return m_now;
        });
        m_busy.clear();
        m_attemptDuration = 0ms;
    }

    void nothingIsOpenedWithoutDevices()
    {
        QCOMPARE(access({}), QStringList());
    }

    void attachedDevicesAreOpenedOnFirstAccess()
    {
        // plugging in alone opens nothing, the first access opens everything
        QVERIFY(m_policy.takeReturnedUrl(m_watch).isEmpty());
        QCOMPARE(access({m_watch, m_phone}), QStringList({m_watch, m_phone}));
    }

    void openDevicesAreNotOpenedAgain()
    {
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
        QCOMPARE(access({m_watch}, {m_watch}), QStringList());
        QCOMPARE(access({m_watch, m_phone}, {m_watch}), QStringList({m_phone}));
    }

    void failedDeviceIsTriedAgainAfterAWhile()
    {
        m_busy = {m_watch};
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
        QCOMPARE(access({m_watch}), QStringList());

        m_now += 10s - 1ms;
        QCOMPARE(access({m_watch}), QStringList());

        m_now += 1ms;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
    }

    void waitGrowsWithEveryFailure_data()
    {
        QTest::addColumn<int>("failures");
        QTest::addColumn<std::chrono::milliseconds>("wait");

        QTest::addRow("first") << 1 << std::chrono::milliseconds(10s);
        QTest::addRow("second") << 2 << std::chrono::milliseconds(20s);
        QTest::addRow("third") << 3 << std::chrono::milliseconds(40s);
        QTest::addRow("fourth") << 4 << std::chrono::milliseconds(60s);
        QTest::addRow("tenth") << 10 << std::chrono::milliseconds(60s);
    }

    void waitGrowsWithEveryFailure()
    {
        QFETCH(int, failures);
        QFETCH(std::chrono::milliseconds, wait);

        m_busy = {m_watch};
        for (int i = 0; i < failures; ++i) {
            m_now += 1h;
            QCOMPARE(access({m_watch}), QStringList({m_watch}));
        }

        m_now += wait - 1ms;
        QCOMPARE(access({m_watch}), QStringList());
        m_now += 1ms;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));

        // a success starts over from the shortest wait
        m_busy.clear();
        m_now += 1h;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
        m_busy = {m_watch};
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
        m_now += 10s;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
    }

    void waitStartsWhenTheAttemptEnds()
    {
        m_busy = {m_watch};
        m_attemptDuration = 25s;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));

        m_now += 10s - 1ms;
        QCOMPARE(access({m_watch}), QStringList());
        m_now += 1ms;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
    }

    void replugEndsTheWait()
    {
        m_busy = {m_watch};
        for (int i = 0; i < 4; ++i) {
            m_now += 1h;
            QCOMPARE(access({m_watch}), QStringList({m_watch}));
        }
        QCOMPARE(access({m_watch}), QStringList());

        m_policy.deviceRemoved(m_watch, QUrl());
        QCOMPARE(access({m_watch}), QStringList({m_watch}));

        // and the next wait is the shortest one
        m_now += 10s;
        QCOMPARE(access({m_watch}), QStringList({m_watch}));
    }

    void failureOfOneDeviceDoesNotHoldAnother()
    {
        m_busy = {m_watch};
        QCOMPARE(access({m_watch, m_phone}), QStringList({m_watch, m_phone}));
        QCOMPARE(access({m_watch, m_phone}, {m_phone}), QStringList());

        m_policy.deviceRemoved(m_phone, QUrl(QStringLiteral("mtp:/Phone")));
        QCOMPARE(access({m_watch, m_phone}), QStringList({m_phone}));
    }

    void unpluggedDeviceIsNotOpened()
    {
        m_policy.deviceRemoved(m_watch, QUrl());
        QCOMPARE(access({m_phone}), QStringList({m_phone}));

        // gone means not attached; one that came back and was not accessed yet is not gone
        QVERIFY(m_policy.isGone(m_watch, {m_phone}));
        QVERIFY(!m_policy.isGone(m_watch, {m_phone, m_watch}));
    }

    void returnedDeviceGivesItsUrlOnce()
    {
        m_policy.deviceRemoved(m_watch, m_watchUrl);
        QVERIFY(m_policy.takeReturnedUrl(m_phone).isEmpty());
        m_now += 5s - 1ms;
        QCOMPARE(m_policy.takeReturnedUrl(m_watch), m_watchUrl);
        QVERIFY(m_policy.takeReturnedUrl(m_watch).isEmpty());

        // too late
        m_policy.deviceRemoved(m_watch, m_watchUrl);
        m_now += 5s;
        QVERIFY(m_policy.takeReturnedUrl(m_watch).isEmpty());

        // never opened, so nothing can show it
        m_policy.deviceRemoved(m_watch, QUrl());
        QVERIFY(m_policy.takeReturnedUrl(m_watch).isEmpty());
    }
};

QTEST_GUILESS_MAIN(MtpOpenPolicyTest)

#include "mtpopenpolicytest.moc"
