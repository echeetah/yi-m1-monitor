#pragma once
#include <QObject>
#include <QProcess>
#include <QString>

/*
 * Wi-Fi прибора: сопряжение с камерой и возврат к прежней сети.
 *
 * Сопряжение не переписано на C++, а запускается готовым build/ble_wifi.py: там
 * уже разобраны все тонкости обмена с камерой (одна сессия gatttool, чтение по
 * handle, дополнительный обмен с RESUME_RELATED), и дублировать это в двух местах
 * значит однажды починить только в одном.
 *
 * ВАЖНО: сопряжение нужно ПОСЛЕ КАЖДОГО включения камеры — при выключении она
 * сбрасывает настройки и меняет пароль. Поэтому «подключиться» это обычное
 * действие оператора, а не однократная настройка.
 *
 * Возврат к прежней сети. Прибор запоминает, в какой сети был до камеры, и
 * возвращается в неё при отключении: иначе после сеанса он остаётся без сети
 * вовсе. Пароль прочитать из системы нельзя, поэтому возврат работает только для
 * сети, заранее описанной в /etc/wpa_supplicant/wpa_supplicant.conf.
 */
class Network : public QObject {
    Q_OBJECT
public:
    explicit Network(QObject* parent = nullptr);

    void pairWithCamera();      // полное сопряжение по BLE
    void leaveCamera();         // отпустить сеть камеры и вернуться к прежней
    void abort();               // прервать всё, что запущено

    bool busy() const { return m_proc && m_proc->state() != QProcess::NotRunning; }
    QString currentSsid() const;
    bool hasPreviousNetwork() const;

signals:
    void progress(const QString& line);
    void paired();
    void pairingFailed(const QString& reason);
    void leftCamera(bool restoredPrevious);

private:
    void rememberCurrentNetwork();

    QProcess* m_proc = nullptr;
    QString m_previousSsid;
};
