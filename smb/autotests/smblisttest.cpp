/*
    SPDX-FileCopyrightText: 2026 Méven Car <meven@kde.org>
    SPDX-License-Identifier: LGPL-2.0-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
*/

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTest>

#include <KIO/ListJob>

#include "run_smbserver.h"

using namespace Qt::Literals::StringLiterals;

class SmbListTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY2(m_server.start(), qUtf8Printable(m_server.lastError()));
    }

    void cleanupTestCase()
    {
        m_server.stop();
    }

    void listDirKeepsNamesThatDifferInCase()
    {
        // Samba on Linux serves both names, so the listing has both.
        const QStringList names{u"README.txt"_s, u"other.txt"_s, u"readme.txt"_s};
        QVERIFY(QDir().mkpath(m_server.serverLocalFilePath(u"cases"_s)));
        for (const QString &name : names) {
            QFile file(m_server.serverLocalFilePath(u"cases/"_s + name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(name.toUtf8()) > 0);
        }
        if (QDir(m_server.serverLocalFilePath(u"cases"_s)).entryList(QDir::Files).size() != names.size()) {
            QSKIP("The folder of the share does not tell names apart by case");
        }

        QUrl url = m_server.baseUrl();
        url.setPath(url.path() + u"/cases"_s);
        auto job = KIO::listDir(url, KIO::HideProgressInfo);
        QStringList listed;
        connect(job, &KIO::ListJob::entries, this, [&listed](KIO::Job *, const KIO::UDSEntryList &entries) {
            for (const KIO::UDSEntry &entry : entries) {
                const QString name = entry.stringValue(KIO::UDSEntry::UDS_NAME);
                if (name != u"."_s) {
                    listed << name;
                }
            }
        });
        QVERIFY2(job->exec(), qUtf8Printable(job->errorString()));

        listed.sort();
        QCOMPARE(listed, names);
    }

private:
    SmbServer m_server;
};

QTEST_GUILESS_MAIN(SmbListTest)

#include "smblisttest.moc"
