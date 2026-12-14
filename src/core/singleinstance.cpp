#include "core/singleinstance.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>
#include <QUrl>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {
constexpr int kMaxPayloadBytes = 2 * 1024 * 1024;

QString normalizeFileArg(const QString &raw) {
    if (raw.startsWith("file://", Qt::CaseInsensitive)) {
        const QUrl url(raw);
        if (url.isLocalFile()) return QFileInfo(url.toLocalFile()).absoluteFilePath();
    }
    return QFileInfo(raw).absoluteFilePath();
}

QString userScopeToken() {
#ifdef Q_OS_UNIX
    const QString prefix = QCoreApplication::organizationName() == "cn.lifly.printkit" ? "uos-" : "";
    return prefix + QString::number(static_cast<qulonglong>(::geteuid()));
#else
    const QString user = qEnvironmentVariable("USERNAME", "default").toLower();
    return QString::fromLatin1(QCryptographicHash::hash(user.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
#endif
}

QByteArray serializeCommand(const LaunchCommand &cmd) {
    QJsonObject obj;
    obj.insert("action", cmd.action);
    QJsonArray arr;
    for (const QString &f : cmd.files) arr.append(f);
    obj.insert("files", arr);
    QByteArray out = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    out.append('\n');
    return out;
}

bool deserializeCommand(const QByteArray &data, LaunchCommand &out) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonObject obj = doc.object();
    out.action = obj.value("action").toString("show");
    out.files.clear();
    const QJsonArray arr = obj.value("files").toArray();
    for (const QJsonValue &v : arr) {
        const QString s = v.toString();
        if (!s.isEmpty()) out.files << s;
    }
    return true;
}
} // namespace

SingleInstance::SingleInstance(QObject *parent) : QObject(parent) {}

SingleInstance::~SingleInstance() {
    if (server) {
        server->close();
        QLocalServer::removeServer(serverName());
    }
    if (lockFile && lockFile->isLocked())
        lockFile->unlock();
}

LaunchCommand SingleInstance::parseArguments(const QStringList &args) {
    LaunchCommand cmd;
    cmd.action = "show";
    bool afterDashDash = false, openFiles = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args[i];
        if (!afterDashDash) {
            if (arg == "--") { afterDashDash = true; continue; }
            if (arg == "--open") { openFiles = true; continue; }
            if (arg == "--quick-print") { cmd.action = "quick-print"; continue; }
            if (arg == "--add") { cmd.action = "add"; continue; }
            if (arg == "--history") { cmd.action = "history"; continue; }
            if (arg == "--settings") { cmd.action = "settings"; continue; }
            if (arg == "--processes") { cmd.action = "processes"; continue; }
            if (arg == "--about") { cmd.action = "about"; continue; }
            if (arg.startsWith('-')) continue;
        }
        if (!arg.isEmpty()) cmd.files << normalizeFileArg(arg);
    }
    if (openFiles && !cmd.files.isEmpty() && cmd.action == "show") cmd.action = "quick-print";
    return cmd;
}

QString SingleInstance::serverName() const {
    return QString("print-kit-ipc-%1").arg(userScopeToken());
}

QString SingleInstance::lockFilePath() const {
    return QDir::temp().filePath(QString("print-kit-%1.lock").arg(userScopeToken()));
}

bool SingleInstance::startPrimary() {
    if (server && server->isListening()) return true;

    lockFile.reset(new QLockFile(lockFilePath()));
    lockFile->setStaleLockTime(0); // Check PID liveness; recover automatically after crash
    if (!lockFile->tryLock(100)) {
        lockFile.reset();
        return false;
    }

    const QString name = serverName();
    QLocalServer::removeServer(name);

    server = new QLocalServer(this);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(name)) {
        // Retry once after removing any stale socket artifact
        QLocalServer::removeServer(name);
        if (!server->listen(name)) {
            delete server;
            server = nullptr;
            lockFile->unlock();
            lockFile.reset();
            return false;
        }
    }
    connect(server, &QLocalServer::newConnection, this, &SingleInstance::handleConnection);
    return true;
}

bool SingleInstance::sendToPrimary(const LaunchCommand &cmd, int timeoutMs) const {
    const QByteArray payload = serializeCommand(cmd);
    const QString name = serverName();
    constexpr int kRetries = 6;
    for (int attempt = 0; attempt < kRetries; ++attempt) {
        QLocalSocket sock;
        sock.connectToServer(name, QIODevice::ReadWrite);
        if (sock.waitForConnected(qMax(250, timeoutMs / 3))) {
            if (sock.write(payload) != payload.size()) {
                sock.disconnectFromServer();
                continue;
            }
            sock.flush();
            QElapsedTimer timer;
            timer.start();
            // On Unix, flush() may synchronously drain the entire write buffer.
            // Qt's waitForBytesWritten() returns false immediately when bytesToWrite() == 0,
            // so only wait while unsent bytes remain.
            bool writeOk = true;
            while (sock.bytesToWrite() > 0) {
                const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
                if (remaining <= 0 || !sock.waitForBytesWritten(remaining)) {
                    writeOk = false;
                    break;
                }
            }
            if (!writeOk) {
                sock.disconnectFromServer();
                continue;
            }

            QByteArray ack;
            while (!ack.contains("OK")) {
                const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
                if (remaining <= 0 || !sock.waitForReadyRead(remaining)) break;
                ack.append(sock.readAll());
            }
            sock.disconnectFromServer();
            return true;
        }
        QThread::msleep(120);
    }
    return false;
}

void SingleInstance::handleConnection() {
    while (server && server->hasPendingConnections()) {
        QLocalSocket *sock = server->nextPendingConnection();
        if (!sock) continue;
        auto *buf = new QByteArray;
        auto *done = new bool(false);

        auto process = [this, sock, buf, done]() {
            if (*done) return;
            const int nl = buf->indexOf('\n');
            if (nl < 0 && sock->state() == QLocalSocket::ConnectedState && buf->size() < kMaxPayloadBytes)
                return;
            *done = true;
            const QByteArray frame = nl >= 0 ? buf->left(nl) : *buf;
            LaunchCommand cmd;
            if (deserializeCommand(frame, cmd)) {
                sock->write("OK\n");
                sock->flush();
                emit commandReceived(cmd);
            } else {
                sock->write("ERR\n");
                sock->flush();
            }
            sock->disconnectFromServer();
        };

        connect(sock, &QLocalSocket::readyRead, sock, [sock, buf, process]() {
            if (buf->size() < kMaxPayloadBytes)
                buf->append(sock->read(kMaxPayloadBytes - buf->size()));
            process();
        });
        connect(sock, &QLocalSocket::disconnected, sock, [sock, buf, done, process]() {
            if (!*done) process();
            delete buf;
            delete done;
            sock->deleteLater();
        });
    }
}
