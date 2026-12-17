#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

/*
 * Каталог настроек камеры.
 *
 * СГЕНЕРИРОВАН из CameraSettings.swift и SettingCatalog.swift приложения для
 * iOS, а не набран руками: значений почти три сотни (только у баланса белого
 * шестьдесят), и каждое — буквальная строка протокола. Опечатка здесь не
 * заметна на глаз, а камера просто откажет.
 *
 * Поле `field` совпадает с именем поля в метаданных потока, поэтому текущее
 * значение берётся оттуда же, откуда мы уже читаем формат съёмки.
 * Записывается настройка командой {"command": cmd, param: value}.
 */
namespace Settings {

struct Item {
    const char* field;      // имя в метаданных потока
    const char* label;      // подпись для оператора
    const char* command;    // команда записи
    const char* param;      // имя параметра в команде
    QStringList values;
};

inline const QVector<Item>& all() {
    static const QVector<Item> items = {
        {"ColorMode", "Colour", "RCChooseColorMode", "ColorMode", {"Standard", "Portrait", "Vivid", "NaturalBW", "HContrastBW"}},
        {"DriveMode", "Drive", "RCDriveModeSet", "DriveMode", {"Single", "Continuous", "2SDelay", "10SDelay"}},
        {"EV", "EV", "RCEVSet", "EV", {"-5.0", "-4.7", "-4.3", "-4.0", "-3.7", "-3.3", "-3.0", "-2.7", "-2.3", "-2.0", "-1.7", "-1.3", "-1.0", "-0.7", "-0.3", "0.0", "0.3", "0.7", "1.0", "1.3", "1.7", "2.0", "2.3", "2.7", "3.0", "3.3", "3.7", "4.0", "4.3", "4.7", "5.0"}},
        {"ExposureMode", "Exposure", "RCSwitchDialMode", "DialMode", {"Auto", "P", "A", "S", "M", "Scene"}},
        {"FileFormat", "File type", "RCFileFormatSet", "FileFormat", {"RAW", "JPG-S", "JPG-M", "JPG-L", "RAWJ-S", "RAWJ-M", "RAWJ-L"}},
        {"Fnumber", "Aperture", "RCFNSet", "Fnumber", {"1.0", "1.2", "1.4", "1.7", "1.8", "2.0", "2.2", "2.5", "2.8", "3.2", "3.5", "4.0", "4.5", "5.0", "5.6", "6.3", "7.1", "8.0", "9.0", "10", "11", "13", "14", "16", "18", "20", "22", "25", "29", "32"}},
        {"FocusMode", "Focus", "RCFocusModeSet", "FocusMode", {"C-AF", "S-AF", "MF"}},
        {"ISOSetting", "ISO", "RCISOSet", "ISO", {"Auto", "100", "200", "400", "800", "1600", "3200", "6400", "12800", "25600"}},
        {"ImageAspect", "Aspect", "RCImageAspect", "ImageAspect", {"4:3", "3:2", "16:9", "1:1"}},
        {"ImageQuality", "Megapixels", "RCImageQualitySet", "ImageQuality", {"50", "20", "16", "8", "3", "VGA"}},
        {"MeteringMode", "Metering", "RCMeteringModeSet", "MeteringMode", {"Multi", "Spot", "CenterWeighted"}},
        {"ShutterSpeed", "Shutter", "RCShutterSpeedSet", "ShutterSpeed", {"TIME", "BULB", "60s", "50s", "40s", "30s", "25s", "20s", "15s", "13s", "10s", "8s", "6s", "5s", "4s", "3.2s", "2.5s", "2s", "1.6s", "1.3s", "1s", "1/1.3s", "1/1.6s", "1/2s", "1/2.5s", "1/3s", "1/4s", "1/5s", "1/6s", "1/8s", "1/10s", "1/13s", "1/15s", "1/20s", "1/25s", "1/30s", "1/40s", "1/50s", "1/60s", "1/80s", "1/100s", "1/125s", "1/160s", "1/200s", "1/250s", "1/320s", "1/400s", "1/500s", "1/640s", "1/800s", "1/1000s", "1/1250s", "1/1600s", "1/2000s", "1/2500s", "1/3200s", "1/4000s"}},
        {"VANR", "Noise reduce", "RCVANoiseReduceSet", "Operate", {"ON", "OFF"}},
        {"VASwitch", "Audio", "RCVASwitchSet", "Operate", {"ON", "OFF"}},
        {"VAVol", "Mic volume", "RCVAVolSet", "Vol", {"10", "25", "50", "75", "100"}},
        {"VideoEis", "Stabilisation", "RCEisSwitchSet", "Operate", {"ON", "OFF"}},
        {"VideoFormat", "Resolution", "RCVideoFormatSet", "Resolution", {"4K_30", "2K_30", "FHD_60", "FHD_30", "FHD_24", "720P_60", "720P_30", "720P_24", "VGA_240"}},
        {"WB", "WB", "RCWBSet", "WB", {"Auto", "Sunny", "Cloudy", "Shadow", "Incandescent", "2000", "2050", "2100", "2150", "2200", "2250", "2300", "2350", "2400", "2450", "2500", "2550", "2600", "2650", "2700", "2750", "2800", "2850", "2900", "2950", "3000", "3100", "3200", "3300", "3400", "3500", "3600", "3700", "3800", "3900", "4000", "4200", "4400", "4600", "4800", "5000", "5200", "5400", "5600", "5800", "6000", "6200", "6400", "6600", "6800", "7000", "7500", "8000", "8500", "9000", "9500", "10000", "10500", "11000", "11500"}},
    };
    return items;
}

/* Набор и порядок плашек зависит от режима — как в оригинале. */
inline QStringList photoOrder() { return {"ExposureMode", "Fnumber", "ShutterSpeed", "EV", "ISOSetting", "WB", "ColorMode", "MeteringMode", "FocusMode", "ImageQuality", "ImageAspect", "FileFormat", "DriveMode"}; }
inline QStringList videoOrder() { return {"VideoFormat", "ExposureMode", "Fnumber", "ShutterSpeed", "EV", "ISOSetting", "WB", "ColorMode", "FocusMode", "VideoEis", "VASwitch", "VANR", "VAVol"}; }

inline const Item* find(const QString& field) {
    for (const Item& i : all())
        if (field == i.field)
            return &i;
    return nullptr;
}

/* Поиск по имени команды: ответ камеры приходит как commandDone(command, ok,
   body), и по нему нужно понять, какая настройка и какое поле имелись в виду. */
inline const Item* findByCommand(const QString& command) {
    for (const Item& i : all())
        if (command == i.command)
            return &i;
    return nullptr;
}

}  // namespace Settings
