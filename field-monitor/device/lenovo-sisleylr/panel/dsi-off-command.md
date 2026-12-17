# Последовательность выключения панели OTM1284A (BOE)

Извлечено из qcom,mdss_dsi_otm1284_boe_720p_video в sisley.dts
(device tree заводской прошивки Lenovo S60-A).

Формат исходника Qualcomm: [dtype, last, vc, ack, wait, dlen_hi, dlen_lo, payload...]

```
  # | type | описание                   | len | wait | payload (hex)
----+------+----------------------------+-----+------+----------------------------------------
  1 | 0x05 | DCS short write, 0 param   |   2 |   50 | 28 00
  2 | 0x05 | DCS short write, 0 param   |   2 |  120 | 10 00
```
