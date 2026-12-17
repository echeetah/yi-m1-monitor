# Вход для задания 12 — приёмник живого потока, эталонная реализация

Работающий код из macOS-приложения (Python/PySide6). Отлажен на реальной камере,
проверен многомесячной эксплуатацией. Его надо перенести на C++.

## Замеренные характеристики потока

| Параметр | Значение |
|---|---|
| Разрешение | 800x600 MJPEG, **всегда одно** независимо от режима записи |
| Битрейт | ~1.7 МБ/с |
| Пакетов UDP | ~1260/с |
| Кадров | ~30/с |
| Порт | 54321 |
| Клиентов | камера обслуживает **одного** |

## Формат

Каждая датаграмма: 12-байтовый заголовок big-endian, затем часть кадра.
```
байты 0..3   номер кадра
байты 4..7   всего частей в кадре
байты 8..11  номер этой части
байты 12..   данные
```
Собранный кадр: **первые 2048 байт — метаданные** (текст с параметрами камеры),
остальное — JPEG.

**Пакеты приходят не по порядку** — Wi-Fi их переставляет. Собирать строго по
номерам частей, а не по порядку прибытия. На этом уже обжигались: сборка
конкатенацией по мере поступления давала битые JPEG.

## Эталонный код

```python
    def _run_live_view_loop(self, sock: socket.socket, actual_rcvbuf: int = 0):
        """The main receive loop: periodic GetCameraStatus poll + camera-vanished detection (M2)
        + reorder-tolerant two-frame-window UDP reassembly (M4) + a periodic forensic log +
        the recording auto-restart monitor tick (M6). Factored out of run() (M4, 2026-07-12) so
        it's testable independent of the BLE/Wi-Fi connect handshake - construct a
        CameraSession, bind any already-connected UDP socket (doesn't have to be
        UDP_PORT_LIVEVIEW), set self._running = True, and call this directly with synthetic
        packets sent to that socket."""
        last_status_poll = 0.0
        consecutive_status_failures = 0
        last_liveview_log = 0.0
        last_auto_restart_check = 0.0

        # Reorder-tolerant TWO-frame-window reassembly (M4, 2026-07-12, ported from the iOS
        # app's v3 LiveViewReceiver - see yi-m1-ios/YiM1Core/Sources/YiM1Core/
        # LiveViewReceiver.swift's doc comment for the full v1->v3 evolution this is based on).
        # UDP guarantees delivery, not order - the original code here treated mere reordering as
        # loss (any out-of-sequence packet killed the whole frame). Keeping up to two frames in
        # assembly simultaneously lets a straggler packet for the previous frame complete it even
        # after the next frame has started arriving (Wi-Fi MAC-layer retransmission routinely
        # causes this) - a frame is dropped only when a third frame index shows up while it's
        # still incomplete (evicted - by then its packets are genuinely not coming), or a newer
        # frame completes first (the older one would be stale on screen anyway).
        #
        # Each pending entry: {"frame_idx", "expected", "pieces" (list, None until received),
        # "received_count", "byte_count"}. `pending` is a list in arrival order, at most 2 long.
        pending = []
        MAX_REASONABLE_PACKET_COUNT = 1024  # sanity bound - real frames are ~30-40 packets
        last_started_for_fps = 0

        valid_frame_count = 0
        dropped_frame_count = 0
        frames_started_count = 0
        dropped_frames_missing_packets = 0
        dropped_frames_expected_packets = 0
        max_recv_gap_ms = 0.0
        recv_gaps_over_50ms_count = 0
        last_recv_time = None

        def evict(frame):
            nonlocal dropped_frame_count, dropped_frames_missing_packets, dropped_frames_expected_packets
            dropped_frame_count += 1
            dropped_frames_missing_packets += frame["expected"] - frame["received_count"]
            dropped_frames_expected_packets += frame["expected"]

        while self._running:
            self._drain_requests_nonblocking()
            if not self._running:
                break

            now = time.time()
            if now - last_status_poll > 5.0:
                status, body = self._send({"command": "GetCameraStatus"})
                # Review finding 2026-07-24: this used to test `status == 200`, so a camera that
                # answered HTTP 200 with an error body (`{"code":<err>}`) counted as healthy and
                # the consecutive-failure counter reset. The camera-vanished detector could then
                # never fire for a camera that is reachable but wedged - precisely the state a
                # half-read response leaves it in (bug #18). is_camera_success checks the body.
                if is_camera_success(status, body):
                    consecutive_status_failures = 0
                    try:
                        self.statusUpdated.emit(json.loads(body).get("data", {}))
                    except Exception:
                        pass
                else:
                    consecutive_status_failures += 1
                    if consecutive_status_failures >= self.CONSECUTIVE_STATUS_FAILURES_LIMIT:
                        self._handle_connection_lost(
                            "Lost connection to the camera (camera off or out of range)")
                        break
                last_status_poll = now
```

### Обратное давление (важно)

```python
                if isinstance(video_format, str) and video_format:
                    self._last_video_format = video_format
                self.liveMetadataUpdated.emit(metadata)

            if self._frame_pending:
                # UI still busy with the previous frame - drop this one rather than queue it.
                self._frames_dropped_backpressure += 1
            else:
                img = QImage.fromData(jpeg_bytes, "JPG")
                if not img.isNull():
                    self._frame_pending = True
                    self.frameReady.emit(img)
```

Смысл: если потребитель не успевает, новый кадр **отбрасывается**, а не встаёт в
очередь. Для живого предпросмотра свежий кадр ценнее полного ряда. Без этого
задержка растёт неограниченно — на macOS это была реальная проблема.
