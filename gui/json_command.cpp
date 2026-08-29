// SPDX-License-Identifier: GPL-3.0-or-later
#include "json_command.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <utility>

#include <signal.h>
#include <unistd.h>

namespace {

class JsonCommand final : public QObject {
public:
    JsonCommand(QString program, QStringList arguments, int outputLimit,
                int timeoutMs, BoundedJsonCallback callback, QObject *parent)
        : QObject(parent), outputLimit_(outputLimit), callback_(std::move(callback)) {
        process_.setParent(this);
        timer_.setParent(this);
        timer_.setSingleShot(true);
        process_.setProgram(std::move(program));
        process_.setArguments(std::move(arguments));
        process_.setChildProcessModifier([]() {
            if (setsid() < 0) _exit(127);
        });
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
        environment.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
        process_.setProcessEnvironment(environment);

        connect(&process_, &QProcess::started, this, [this]() {
            processGroup_ = process_.processId();
        });
        connect(&process_, &QProcess::readyReadStandardOutput, this, [this]() {
            output_.append(process_.readAllStandardOutput());
            if (output_.size() > outputLimit_) fail(QStringLiteral("output-too-large"));
        });
        connect(&process_, &QProcess::readyReadStandardError, this, [this]() {
            const QByteArray available = process_.readAllStandardError();
            const int remaining = 16 * 1024 - errorOutput_.size();
            if (remaining > 0) errorOutput_.append(available.left(remaining));
        });
        connect(&process_, &QProcess::errorOccurred, this,
                [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) fail(QStringLiteral("start-failed"));
        });
        connect(&process_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this](int exitCode, QProcess::ExitStatus status) {
            output_.append(process_.readAllStandardOutput());
            if (output_.size() > outputLimit_) {
                fail(QStringLiteral("output-too-large"));
                return;
            }
            if (status != QProcess::NormalExit) {
                fail(QStringLiteral("process-crashed"));
                return;
            }
            if (output_.isEmpty()) {
                complete(exitCode, QJsonObject(), QStringLiteral("empty-output"));
                return;
            }
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(output_, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
                complete(exitCode, QJsonObject(), QStringLiteral("invalid-json"));
                return;
            }
            complete(exitCode, document.object(), QString());
        });
        connect(&timer_, &QTimer::timeout, this,
                [this]() { fail(QStringLiteral("timeout")); });
        timer_.start(timeoutMs);
        process_.start();
    }

    ~JsonCommand() override {
        finished_ = true;
        timer_.stop();
        QObject::disconnect(&process_, nullptr, this, nullptr);
        QObject::disconnect(&timer_, nullptr, this, nullptr);
        terminateProcessGroup();
        if (process_.state() != QProcess::NotRunning)
            process_.waitForFinished(3000);
    }

private:
    void terminateProcessGroup() {
        if (processGroup_ > 0) (void)kill(-static_cast<pid_t>(processGroup_), SIGKILL);
        if (process_.state() != QProcess::NotRunning) process_.kill();
    }

    void fail(const QString &reason) {
        if (finished_) return;
        terminateProcessGroup();
        complete(-1, QJsonObject(), reason);
    }

    void complete(int exitCode, const QJsonObject &object, const QString &reason) {
        if (finished_) return;
        finished_ = true;
        timer_.stop();
        terminateProcessGroup();
        BoundedJsonCallback callback = std::move(callback_);
        callback(exitCode, object, reason);
        deleteLater();
    }

    QProcess process_;
    QTimer timer_;
    QByteArray output_;
    QByteArray errorOutput_;
    int outputLimit_ = 0;
    qint64 processGroup_ = 0;
    BoundedJsonCallback callback_;
    bool finished_ = false;
};

} // namespace

void runBoundedJsonCommand(QObject *owner, const QString &program,
                           const QStringList &arguments, int outputLimit,
                           int timeoutMs, BoundedJsonCallback callback) {
    new JsonCommand(program, arguments, outputLimit, timeoutMs,
                    std::move(callback), owner);
}
