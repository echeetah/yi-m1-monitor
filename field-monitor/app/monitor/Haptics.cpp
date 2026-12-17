#include "Haptics.h"
#include <QDebug>
#include <QDir>
#include <QTimer>
#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <cstring>

Haptics::~Haptics() {
    if (m_fd >= 0) {
        if (m_effectId >= 0)
            ioctl(m_fd, EVIOCRMFF, m_effectId);
        ::close(m_fd);
    }
}

bool Haptics::open() {
    const QStringList nodes = QDir("/dev/input")
            .entryList({"event*"}, QDir::System | QDir::Files, QDir::Name);

    for (const QString& node : nodes) {
        const QString path = "/dev/input/" + node;
        const int fd = ::open(path.toUtf8().constData(), O_RDWR);
        if (fd < 0)
            continue;

        /* Умеет ли узел force-feedback вообще и рокот в частности. Тачскрин и
           кнопки тоже лежат в /dev/input, и открыть их на запись можно — но
           эффект туда не загрузится, а мы бы этого не заметили. */
        unsigned long ffBits[(FF_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ffBits)), ffBits) < 0 ||
            !(ffBits[FF_RUMBLE / (8 * sizeof(unsigned long))] &
              (1UL << (FF_RUMBLE % (8 * sizeof(unsigned long)))))) {
            ::close(fd);
            continue;
        }

        struct ff_effect effect;
        std::memset(&effect, 0, sizeof(effect));
        effect.type = FF_RUMBLE;
        effect.id = -1;                     // -1 — «выдай новый», ядро впишет свой
        /* 45 мс — подобрано на живом приборе: 22 мс едва чувствовались, 35 были
           слабее щелчка клавиши. Крутить можно ТОЛЬКО это число: сила ниже уже
           максимальная, и слабость короткого толчка не в ней, а в инерции
           мотора — за 20 мс он едва успевает раскрутиться. Дальше 50 мс щелчок
           начинает расплываться в дрожь. */
        effect.replay.length = 45;          // мс
        effect.replay.delay = 0;
        /* Полная сила: мотор в этом аппарате слабый, и половина громкости на
           ощупь неотличима от её отсутствия. */
        effect.u.rumble.strong_magnitude = 0xFFFF;
        effect.u.rumble.weak_magnitude = 0;

        if (ioctl(fd, EVIOCSFF, &effect) < 0) {
            ::close(fd);
            continue;
        }

        m_fd = fd;
        m_effectId = effect.id;
        m_path = path;
        qInfo("вибромотор: %s, эффект %d", qPrintable(path), m_effectId);
        return true;
    }

    /* Молча работать без мотора — норма: узел вибромотора включается в дереве
       устройств, и на старом ядре его просто нет. */
    qInfo("вибромотор не найден — отклик на нажатия выключен");
    return false;
}

void Haptics::burst(int count) {
    if (!isReady() || count <= 0)
        return;
    /* Толчки идут через таймер, а не подряд в цикле: эффект длится 45 мс, и
       запуск следующего сразу поверх предыдущего мотор сливает в одну долгую
       вибрацию, которую от одиночного толчка не отличить. */
    for (int i = 0; i < count; ++i)
        QTimer::singleShot(i * 220, [this]() { tap(); });
}

void Haptics::tap() {
    if (!isReady())
        return;
    struct input_event play;
    std::memset(&play, 0, sizeof(play));
    play.type = EV_FF;
    play.code = m_effectId;
    play.value = 1;                 // одно проигрывание
    /* Результат записи намеренно игнорируем: отклик — украшение, и падать или
       сорить в журнал из-за него на каждое касание нельзя. */
    (void)!::write(m_fd, &play, sizeof(play));
}
