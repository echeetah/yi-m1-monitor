# Вход для задания 06 — текущая реализация фокус-пикинга

Это работающий код из macOS-приложения (PySide6). Его надо перенести на GPU.
Приложение целиком: 3274 строки, из них главное окно 1680, сетевой слой 1221.

## Текущая реализация (numpy, CPU)

```python
    #: Sobel gradient magnitude (|gx|+|gy| on a 0-255 grey frame) above which a pixel counts as
    #: "in focus" and gets painted. Tunable: lower = more of the frame lights up. ~150 lands
    #: close to what cv2.Canny(60, 180) used to mark, without the hysteresis pass.
    PEAKING_EDGE_THRESHOLD = 150

    def _compute_peaking(self, image: QImage) -> Optional[QImage]:
        """Focus peaking (2026-07-19, iOS parity; numpy-only since 2026-07-20 - see the import
        block for why cv2 had to go): Sobel edge magnitude of the live frame, painted amber on a
        transparent overlay. Pure-numpy slicing convolution on a ~640x480 frame is a few ms,
        cheap enough per delivered frame on the GUI thread (unlike iOS, where MainActor
        contention interacts with the stream's frame-dropping policy and forced it off-thread).
        A plain gradient threshold is also what most focus-peaking implementations use - it
        marks high local contrast, which is exactly "what's sharp"."""
        rgb = image.convertToFormat(QImage.Format.Format_RGB888)
        w, h = rgb.width(), rgb.height()
        if w < 3 or h < 3:
            return None
        buf = np.frombuffer(rgb.constBits(), np.uint8, count=rgb.sizeInBytes())
        arr = buf.reshape(h, rgb.bytesPerLine())[:, : w * 3].reshape(h, w, 3)
        # Rec. 601 luma, float32 so the gradient math doesn't wrap around uint8.
        g = (arr[:, :, 0] * 0.299 + arr[:, :, 1] * 0.587 + arr[:, :, 2] * 0.114).astype(np.float32)
        # 3x3 Sobel via slicing (no scipy): each term is the shifted neighbourhood.
        gx = ((g[:-2, 2:] + 2 * g[1:-1, 2:] + g[2:, 2:])
              - (g[:-2, :-2] + 2 * g[1:-1, :-2] + g[2:, :-2]))
        gy = ((g[2:, :-2] + 2 * g[2:, 1:-1] + g[2:, 2:])
              - (g[:-2, :-2] + 2 * g[:-2, 1:-1] + g[:-2, 2:]))
        magnitude = np.abs(gx) + np.abs(gy)  # L1 - as good as sqrt for a threshold, cheaper
        rgba = np.zeros((h, w, 4), np.uint8)
        # The Sobel result is (h-2, w-2) - it has no values for the 1px border, so inset it.
        rgba[1:-1, 1:-1][magnitude > self.PEAKING_EDGE_THRESHOLD] = (245, 166, 35, 230)  # ACCENT
        return QImage(rgba.data, w, h, w * 4, QImage.Format.Format_RGBA8888).copy()

```
