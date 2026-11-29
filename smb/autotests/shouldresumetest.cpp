/*
    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
    SPDX-FileCopyrightText: 2021 Harald Sitter <sitter@kde.org>
*/

#include <utility>

#include <unistd.h>

#include <QProcess>
#include <QScopeGuard>
#include <QTest>

#include <KIO/Job>

#include "transfer_resume.h"

struct FakeWorker {
    struct FakeError {
        int id;
        QString message;
    };

    void error(int id, const QString &message)
    {
        m_errors.push_back(FakeError{id, message});
    }

    bool configValue(const QString &key, bool defaultValue) const
    {
        return m_config.value(key, defaultValue);
    }

    bool canResume(KIO::filesize_t offset)
    {
        Q_UNUSED(offset); // in reality this is a user query, always assume the user says yes for now
        return true;
    }

    void debugErrors()
    {
        for (const auto &error : std::as_const(m_errors)) {
            qDebug() << "ERROR{" << KIO::buildErrorString(error.id, error.message) << "}";
        }
    }

    QList<FakeError> m_errors;
    QHash<QString, bool> m_config = {{"MarkPartial", true}};
};

class ShouldResumeTest : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_tmpDir;
private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_tmpDir.isValid());
        const QString fixturesPath = QFINDTESTDATA("fixtures/.");
        QProcess proc;
        proc.setProcessChannelMode(QProcess::ForwardedChannels);
        proc.start("cp", {"-rv", fixturesPath, m_tmpDir.path()});
        QVERIFY(proc.waitForFinished());
        QCOMPARE(proc.exitCode(), 0);
    }

    QString tmpPath(const QString &subpath)
    {
        return QDir(m_tmpDir.path()).filePath(subpath);
    }

    QUrl tmpUrl(const QString &subpath)
    {
        return QUrl::fromLocalFile(tmpPath(subpath));
    }

    void noResumeButPartial()
    {
        // NB: this has no fixture ;)
        FakeWorker worker;

        auto url = tmpUrl("noResumeButPartial/thing");
        auto partUrl = tmpUrl("noResumeButPartial/thing.part");
        auto resumeVariant = Transfer::shouldResume<QFileResumeIO>(url, KIO::JobFlags(), &worker);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        auto resume = std::get<TransferContext>(resumeVariant);
        QCOMPARE(resume.resuming, false);
        QCOMPARE(resume.destination, partUrl);
        QCOMPARE(resume.completeDestination, url);
        QCOMPARE(resume.partDestination, partUrl);

        QDir().mkdir(tmpPath("noResumeButPartial"));
        QFile part(partUrl.toLocalFile());
        QVERIFY(part.open(QFile::WriteOnly));
        part.write("");
        QVERIFY(Transfer::concludeResumeHasError<QFileResumeIO>(WorkerResult::pass(), resume, &worker).success());
        QVERIFY(QFileInfo::exists(url.toLocalFile()));
        QVERIFY(!QFileInfo::exists(partUrl.toLocalFile()));
    }

    void noResumeAndNoPartial()
    {
        // NB: this has no fixture ;)
        FakeWorker worker;
        worker.m_config["MarkPartial"] = false;

        auto url = tmpUrl("noResumeAndNoPartial/thing");
        auto resumeVariant = Transfer::shouldResume<QFileResumeIO>(url, KIO::JobFlags(), &worker);
        worker.debugErrors();
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        auto resume = std::get<TransferContext>(resumeVariant);
        QCOMPARE(resume.resuming, false);
        QCOMPARE(resume.destination, url);
        QCOMPARE(resume.completeDestination, url);
        QCOMPARE(resume.partDestination, QUrl());
        QVERIFY(Transfer::concludeResumeHasError<QFileResumeIO>(WorkerResult::pass(), resume, &worker).success());
    }

    void resume()
    {
        FakeWorker worker;

        auto url = tmpUrl("resume/thing");
        auto partUrl = tmpUrl("resume/thing.part");
        auto resumeVariant = Transfer::shouldResume<QFileResumeIO>(url, KIO::JobFlags(), &worker);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        auto resume = std::get<TransferContext>(resumeVariant);
        QCOMPARE(resume.resuming, true);
        QCOMPARE(resume.destination, partUrl);
        QCOMPARE(resume.completeDestination, url);
        QCOMPARE(resume.partDestination, partUrl);

        QVERIFY(Transfer::concludeResumeHasError<QFileResumeIO>(WorkerResult::pass(), resume, &worker).success());
        QVERIFY(QFileInfo::exists(url.toLocalFile()));
        QVERIFY(!QFileInfo::exists(partUrl.toLocalFile()));
    }

    void resumeInPlace()
    {
        FakeWorker worker;

        auto url = tmpUrl("resumeInPlace/thing");
        auto resumeVariant = Transfer::shouldResume<QFileResumeIO>(url, KIO::Resume, &worker);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        auto resume = std::get<TransferContext>(resumeVariant);
        QCOMPARE(resume.resuming, true);
        QCOMPARE(resume.destination, url);
        QCOMPARE(resume.completeDestination, url);
        QCOMPARE(resume.partDestination, url);

        QVERIFY(Transfer::concludeResumeHasError<QFileResumeIO>(WorkerResult::pass(), resume, &worker).success());
        QVERIFY(QFileInfo::exists(url.toLocalFile()));
    }

    void noResumeInPlace()
    {
        FakeWorker worker;

        auto url = tmpUrl("resumeInPlace/thing"); // intentionally the same path this scenario errors out
        auto resumeVariant = Transfer::shouldResume<QFileResumeIO>(url, KIO::JobFlags(), &worker);
        QVERIFY(std::holds_alternative<WorkerResult>(resumeVariant));
        auto result = std::get<WorkerResult>(resumeVariant);
        QCOMPARE(result.error(), KIO::ERR_FILE_ALREADY_EXIST);
    }

    // A new file of one segment is written under its own name, without a ".part" file.
    void newSmallFileHasItsOwnName()
    {
        FakeWorker worker;
        QDir().mkdir(tmpPath("newSmallFile"));
        const QUrl url = tmpUrl("newSmallFile/thing");
        int fd = -1;
        auto resumeVariant = Transfer::createNewFileOrResume<QFileResumeIO>(url, KIO::JobFlags(), c_minSegmentSize, 0600, &fd, &worker);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        const auto resume = std::get<TransferContext>(resumeVariant);
        QVERIFY(resume.newFile);
        QCOMPARE(resume.destination, url);
        QCOMPARE(resume.completeDestination, url);
        QVERIFY(fd >= 0);
        QCOMPARE(::write(fd, "data", 4), 4);
        QCOMPARE(::close(fd), 0);

        QVERIFY(Transfer::concludeResumeHasError<QFileResumeIO>(WorkerResult::pass(), resume, &worker).success());
        QFile file(url.toLocalFile());
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("data"));
        QVERIFY(!QFileInfo::exists(tmpPath("newSmallFile/thing.part")));
    }

    // A new file that is incomplete after an error or a cancel is removed.
    void incompleteNewSmallFileIsRemoved()
    {
        FakeWorker worker;
        QDir().mkdir(tmpPath("incompleteNewSmallFile"));
        const QUrl url = tmpUrl("incompleteNewSmallFile/thing");
        int fd = -1;
        auto resumeVariant = Transfer::createNewFileOrResume<QFileResumeIO>(url, KIO::JobFlags(), 4, 0600, &fd, &worker);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        QVERIFY(fd >= 0);
        QCOMPARE(::close(fd), 0);

        const WorkerResult failure = WorkerResult::fail(KIO::ERR_CANNOT_WRITE, url.toDisplayString());
        const WorkerResult result = Transfer::concludeResumeHasError<QFileResumeIO>(failure, std::get<TransferContext>(resumeVariant), &worker);
        QCOMPARE(result.error(), KIO::ERR_CANNOT_WRITE);
        QVERIFY(!QFileInfo::exists(url.toLocalFile()));
    }

    // A name that is taken keeps its file, and the copy reports the conflict.
    void newSmallFileWithATakenNameKeepsTheFile()
    {
        FakeWorker worker;
        QDir().mkdir(tmpPath("takenName"));
        const QUrl url = tmpUrl("takenName/thing");
        QFile existing(url.toLocalFile());
        QVERIFY(existing.open(QFile::WriteOnly));
        existing.write("old");
        existing.close();

        int fd = 0;
        auto resumeVariant = Transfer::createNewFileOrResume<QFileResumeIO>(url, KIO::JobFlags(), 4, 0600, &fd, &worker);
        QCOMPARE(fd, -1);
        QVERIFY(std::holds_alternative<WorkerResult>(resumeVariant));
        QCOMPARE(std::get<WorkerResult>(resumeVariant).error(), KIO::ERR_FILE_ALREADY_EXIST);
        QVERIFY(existing.open(QFile::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("old"));
    }

    void copyThroughAPartFile_data()
    {
        QTest::addColumn<int>("flags");
        QTest::addColumn<qint64>("size");
        QTest::newRow("larger than one segment") << int(KIO::JobFlags()) << qint64(c_minSegmentSize + 1);
        QTest::newRow("overwrite") << int(KIO::Overwrite) << qint64(4);
        QTest::newRow("resume") << int(KIO::Resume) << qint64(4);
    }

    // A copy that is larger than one segment, overwrites or resumes goes through a ".part" file.
    void copyThroughAPartFile()
    {
        QFETCH(int, flags);
        QFETCH(qint64, size);
        FakeWorker worker;
        QDir().mkdir(tmpPath("partFile"));
        const QUrl url = tmpUrl("partFile/thing");
        int fd = 0;
        auto resumeVariant = Transfer::createNewFileOrResume<QFileResumeIO>(url, KIO::JobFlags(flags), size, 0600, &fd, &worker);
        QCOMPARE(fd, -1);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        const auto resume = std::get<TransferContext>(resumeVariant);
        QVERIFY(!resume.newFile);
        QCOMPARE(resume.destination, tmpUrl("partFile/thing.part"));
        QVERIFY(!QFileInfo::exists(url.toLocalFile()));
    }

    // A file that cannot be created leaves the copy to a ".part" file, whose open reports the reason.
    void newSmallFileThatCannotBeCreatedGoesThroughAPartFile()
    {
        if (::geteuid() == 0) {
            QSKIP("root writes in any folder");
        }
        FakeWorker worker;
        QDir().mkdir(tmpPath("readOnly"));
        QVERIFY(QFile::setPermissions(tmpPath("readOnly"), QFile::ReadOwner | QFile::ExeOwner));
        const auto restore = qScopeGuard([this] {
            QFile::setPermissions(tmpPath("readOnly"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        });
        const QUrl url = tmpUrl("readOnly/thing");
        int fd = 0;
        auto resumeVariant = Transfer::createNewFileOrResume<QFileResumeIO>(url, KIO::JobFlags(), 4, 0600, &fd, &worker);
        QCOMPARE(fd, -1);
        QVERIFY(std::holds_alternative<TransferContext>(resumeVariant));
        QCOMPARE(std::get<TransferContext>(resumeVariant).destination, tmpUrl("readOnly/thing.part"));
        QVERIFY(!QFileInfo::exists(url.toLocalFile()));
    }
};

QTEST_GUILESS_MAIN(ShouldResumeTest)

#include "shouldresumetest.moc"
