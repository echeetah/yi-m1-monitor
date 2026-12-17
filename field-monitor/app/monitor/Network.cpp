#include "Network.h"
#include <QDebug>
#include <QFile>
#include <QRegularExpression>

static const char* PAIR_SCRIPT = "/root/ble_wifi.py";
static const char* HOME_CONF = "/etc/wpa_supplicant/wpa_supplicant.conf";
static const char* IFACE = "wlan0";

Network::Network(QObject* parent) : QObject(parent) {}

QString Network::currentSsid() const {
    QProcess p;
    p.start("wpa_cli", {"-i", IFACE, "status"});
    p.waitForFinished(3000);
    const QString out = QString::fromUtf8(p.readAllStandardOutput());
    const QRegularExpression rx("^ssid=(.*)$", QRegularExpression::MultilineOption);
    const auto m = rx.match(out);
    return m.hasMatch() ? m.captured(1).trimmed() : QString();
}

bool Network::hasPreviousNetwork() const {
    return QFile::exists(HOME_CONF);
}

void Network::rememberCurrentNetwork() {
    const QString ssid = currentSsid();
    // Сеть камеры прежней не считаем — возвращаться в неё бессмысленно.
    if (!ssid.isEmpty() && !ssid.startsWith("YI_M1"))
        m_previousSsid = ssid;
}

void Network::pairWithCamera() {
    if (busy())
        return;
    rememberCurrentNetwork();

    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::readyRead, this, [this]() {
        const QString chunk = QString::fromUtf8(m_proc->readAll());
        for (const QString& line : chunk.split('\n', Qt::SkipEmptyParts))
            emit progress(line.trimmed());
    });
    connect(m_proc, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus) {
        if (code == 0)
            emit paired();
        else
            emit pairingFailed("pairing did not finish");
        m_proc->deleteLater();
        m_proc = nullptr;
    });
    /* -u: без буферизации, иначе ход сопряжения виден только в самом конце.
       --pair: сразу в Bluetooth, не тратя время на заведомо мёртвые ключи —
       нажали «сопряжение», значит камеру выключали и пароль сменился. */
    m_proc->start("python3", {"-u", PAIR_SCRIPT, "--pair"});
}

void Network::leaveCamera() {
    abort();
    QProcess::execute("killall", {"wpa_supplicant"});
    QProcess::execute("killall", {"udhcpc"});

    /* ВОЗВРАТА К ДОМАШНЕЙ СЕТИ НЕТ — и не нужно. Прибор делается под одну
       камеру и в поле, никакой другой сети рядом не бывает. Раньше отключение
       поднимало wpa_supplicant с домашним конфигом и минуту ждало аренды DHCP,
       которой неоткуда взяться; в журнале это выглядело как «udhcpc
       broadcasting discover» без конца и мешало следующему подключению.
       Просто опускаем интерфейс: радио свободно, следующее сопряжение начнётся
       с чистого места. */
    QProcess::execute("ip", {"link", "set", IFACE, "down"});
    qInfo("сеть камеры отпущена, wlan0 опущен");
    emit leftCamera(false);
}

void Network::abort() {
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->kill();
        m_proc->waitForFinished(2000);
    }
    QProcess::execute("pkill", {"-f", "ble_wifi.py"});
    QProcess::execute("pkill", {"gatttool"});
}
