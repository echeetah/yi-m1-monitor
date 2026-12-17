#!/usr/bin/env python3
"""Изображает камеру: шлёт по UDP настоящий кадр в том же формате, что YI M1.

Раньше здесь лежал синтетический JPEG 16x16, повторённый 50 раз. Это не проверка:
TurboJPEG декодирует только первый кадр из склейки, то есть на экран выходил
квадратик 16x16, а не кадр 800x600. Ни время декодирования, ни частота кадров,
ни размер текстуры при этом ничего не значили.

Теперь шлётся app/tests/sample-frame.jpg — настоящий кадр с камеры, тот самый,
на котором делался замер производительности из задания 13.

Формат, как у камеры:
  - кадр = 2048 байт метаданных + JPEG;
  - кадр режется на куски по 1400 байт;
  - у каждого куска заголовок 12 байт, big-endian: номер кадра, всего кусков,
    номер куска.

Использование:
    ./dummy_camera.py [адрес] [--fps N] [--loss ДОЛЯ]

--loss задаёт долю выброшенных кусков. Приёмник обязан пережить недобранный
кадр: не залипнуть, не испортить память и продолжить показывать следующие.
"""

import argparse
import os
import random
import socket
import struct
import sys
import time

PACKET_SIZE = 1400
PORT = 54321
METADATA_SIZE = 2048

HERE = os.path.dirname(os.path.abspath(__file__))
FRAME_PATH = os.path.normpath(os.path.join(HERE, "..", "tests", "sample-frame.jpg"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host", nargs="?", default="172.16.42.1")
    ap.add_argument("--fps", type=float, default=30.0)
    ap.add_argument("--loss", type=float, default=0.0,
                    help="доля теряемых кусков, 0..1")
    ap.add_argument("--frame", default=FRAME_PATH)
    args = ap.parse_args()

    if not os.path.exists(args.frame):
        print("нет файла кадра: %s" % args.frame, file=sys.stderr)
        return 1

    jpeg = open(args.frame, "rb").read()
    if jpeg[:2] != b"\xff\xd8":
        print("это не JPEG: %s" % args.frame, file=sys.stderr)
        return 1

    # Метаданные камеры побайтно не воспроизводим: приёмник их отбрасывает,
    # ему важен только размер блока.
    metadata = b"dummy_camera\n".ljust(METADATA_SIZE, b"\0")
    frame_data = metadata + jpeg

    pieces = [frame_data[i:i + PACKET_SIZE]
              for i in range(0, len(frame_data), PACKET_SIZE)]
    total = len(pieces)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    period = 1.0 / args.fps if args.fps > 0 else 0.0

    print("кадр %s: JPEG %d байт, с метаданными %d, кусков %d"
          % (os.path.basename(args.frame), len(jpeg), len(frame_data), total))
    print("шлём на %s:%d, %.1f к/с, потери %.0f%%"
          % (args.host, PORT, args.fps, args.loss * 100))

    frame_idx = 0
    try:
        while True:
            started = time.monotonic()
            order = list(range(total))
            random.shuffle(order)   # в жизни куски тоже приходят не по порядку
            for piece_idx in order:
                if args.loss and random.random() < args.loss:
                    continue
                header = struct.pack("!III", frame_idx, total, piece_idx)
                sock.sendto(header + pieces[piece_idx], (args.host, PORT))
            frame_idx += 1
            delay = period - (time.monotonic() - started)
            if delay > 0:
                time.sleep(delay)
    except KeyboardInterrupt:
        print("\nотправлено кадров: %d" % frame_idx)
    return 0


if __name__ == "__main__":
    sys.exit(main())
