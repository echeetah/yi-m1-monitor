#pragma once
#include <QString>

/* Рисует заставку в /dev/fb0 и возвращает управление. Нужна на время загрузки
   системы, пока интерфейса ещё нет: разбор — у определения.
   Запускается как `yi-monitor --splash [подпись]`. */
bool drawSplashToFramebuffer(const QString& note = QString());

/* Тот же кадр, но в файл — готовым куском памяти под фреймбуфер.
   Нужен для initramfs: там нашего приложения нет, зато `cat файл > /dev/fb0`
   рисует заставку за миллисекунды и на четыре секунды раньше, чем успела бы
   служба (система к тому моменту ещё не смонтирована). */
bool writeSplashRaw(const QString& path, const QString& note = QString());
