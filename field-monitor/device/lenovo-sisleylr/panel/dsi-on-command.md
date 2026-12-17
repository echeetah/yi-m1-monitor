# Последовательность включения панели OTM1284A (BOE) 720x1280

Извлечено из qcom,mdss_dsi_otm1284_boe_720p_video в sisley.dts
(device tree заводской прошивки Lenovo S60-A).

Формат исходника Qualcomm: [dtype, last, vc, ack, wait, dlen_hi, dlen_lo, payload...]

```
  # | type | описание                   | len | wait | payload (hex)
----+------+----------------------------+-----+------+----------------------------------------
  1 | 0x29 | Generic long write         |   2 |    0 | 00 00
  2 | 0x29 | Generic long write         |   4 |    0 | ff 12 84 01
  3 | 0x29 | Generic long write         |   2 |    0 | 00 80
  4 | 0x29 | Generic long write         |   3 |    0 | ff 12 84
  5 | 0x29 | Generic long write         |   2 |    0 | 00 91
  6 | 0x29 | Generic long write         |   2 |    0 | b0 92
  7 | 0x29 | Generic long write         |   2 |    0 | 00 80
  8 | 0x29 | Generic long write         |  10 |    0 | c0 00 64 00 0f 11 00 64 0f 11
  9 | 0x29 | Generic long write         |   2 |    0 | 00 90
 10 | 0x29 | Generic long write         |   7 |    0 | c0 00 5c 00 01 00 04
 11 | 0x29 | Generic long write         |   2 |    0 | 00 a4
 12 | 0x29 | Generic long write         |   2 |    0 | c0 00
 13 | 0x29 | Generic long write         |   2 |    0 | 00 b3
 14 | 0x29 | Generic long write         |   3 |    0 | c0 00 55
 15 | 0x29 | Generic long write         |   2 |    0 | 00 81
 16 | 0x29 | Generic long write         |   2 |    0 | c1 55
 17 | 0x29 | Generic long write         |   2 |    0 | 00 90
 18 | 0x29 | Generic long write         |   5 |    0 | f5 02 11 02 15
 19 | 0x29 | Generic long write         |   2 |    0 | 00 90
 20 | 0x29 | Generic long write         |   2 |    0 | c5 50
 21 | 0x29 | Generic long write         |   2 |    0 | 00 94
 22 | 0x29 | Generic long write         |   2 |    0 | c5 66
 23 | 0x29 | Generic long write         |   2 |    0 | 00 b2
 24 | 0x29 | Generic long write         |   3 |    0 | f5 00 00
 25 | 0x29 | Generic long write         |   2 |    0 | 00 b4
 26 | 0x29 | Generic long write         |   3 |    0 | f5 00 00
 27 | 0x29 | Generic long write         |   2 |    0 | 00 b6
 28 | 0x29 | Generic long write         |   3 |    0 | f5 00 00
 29 | 0x29 | Generic long write         |   2 |    0 | 00 b8
 30 | 0x29 | Generic long write         |   3 |    0 | f5 00 00
 31 | 0x29 | Generic long write         |   2 |    0 | 00 94
 32 | 0x29 | Generic long write         |   3 |    0 | f5 00 00
 33 | 0x29 | Generic long write         |   2 |    0 | 00 d2
 34 | 0x29 | Generic long write         |   3 |    0 | f5 06 15
 35 | 0x29 | Generic long write         |   2 |    0 | 00 b4
 36 | 0x29 | Generic long write         |   2 |    0 | c5 cc
 37 | 0x29 | Generic long write         |   2 |    0 | 00 a0
 38 | 0x29 | Generic long write         |  15 |    0 | c4 05 10 06 02 05 15 10 05 10 07 02 05 15 10
 39 | 0x29 | Generic long write         |   2 |    0 | 00 b0
 40 | 0x29 | Generic long write         |   3 |    0 | c4 00 00
 41 | 0x29 | Generic long write         |   2 |    0 | 00 91
 42 | 0x29 | Generic long write         |   3 |    0 | c5 19 52
 43 | 0x29 | Generic long write         |   2 |    0 | 00 00
 44 | 0x29 | Generic long write         |   3 |    0 | d8 bc bc
 45 | 0x29 | Generic long write         |   2 |    0 | 00 b3
 46 | 0x29 | Generic long write         |   2 |    0 | c5 84
 47 | 0x29 | Generic long write         |   2 |    0 | 00 bb
 48 | 0x29 | Generic long write         |   2 |    0 | c5 8a
 49 | 0x29 | Generic long write         |   2 |    0 | 00 82
 50 | 0x29 | Generic long write         |   2 |    0 | c4 0a
 51 | 0x29 | Generic long write         |   2 |    0 | 00 b2
 52 | 0x29 | Generic long write         |   2 |    0 | c5 40
 53 | 0x29 | Generic long write         |   2 |    0 | 00 81
 54 | 0x29 | Generic long write         |   3 |    0 | c4 82 0a
 55 | 0x29 | Generic long write         |   2 |    0 | 00 c6
 56 | 0x29 | Generic long write         |   2 |    0 | b0 03
 57 | 0x29 | Generic long write         |   2 |    0 | 00 c2
 58 | 0x29 | Generic long write         |   2 |    0 | f5 40
 59 | 0x29 | Generic long write         |   2 |    0 | 00 c3
 60 | 0x29 | Generic long write         |   2 |    0 | f5 85
 61 | 0x29 | Generic long write         |   2 |    0 | 00 00
 62 | 0x29 | Generic long write         |  21 |    0 | e1 00 09 10 1b 27 36 38 68 59 78 8b 76 85 5d 55 47 35 20 10 00
 63 | 0x29 | Generic long write         |   2 |    0 | 00 00
 64 | 0x29 | Generic long write         |  21 |    0 | e2 00 09 10 1b 27 36 38 68 59 78 8b 76 85 5d 55 47 35 20 10 00
 65 | 0x29 | Generic long write         |   2 |    0 | 00 80
 66 | 0x29 | Generic long write         |  12 |    0 | cb 00 00 00 00 00 00 00 00 00 00 00
 67 | 0x29 | Generic long write         |   2 |    0 | 00 90
 68 | 0x29 | Generic long write         |  16 |    0 | cb 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
 69 | 0x29 | Generic long write         |   2 |    0 | 00 a0
 70 | 0x29 | Generic long write         |  16 |    0 | cb 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
 71 | 0x29 | Generic long write         |   2 |    0 | 00 b0
 72 | 0x29 | Generic long write         |  16 |    0 | cb 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
 73 | 0x29 | Generic long write         |   2 |    0 | 00 c0
 74 | 0x29 | Generic long write         |  16 |    0 | cb 05 05 05 05 05 05 00 00 00 00 00 00 00 00 00
 75 | 0x29 | Generic long write         |   2 |    0 | 00 d0
 76 | 0x29 | Generic long write         |  16 |    0 | cb 00 00 00 00 00 05 05 05 05 05 05 05 05 00 00
 77 | 0x29 | Generic long write         |   2 |    0 | 00 e0
 78 | 0x29 | Generic long write         |  15 |    0 | cb 00 00 00 00 00 00 00 00 00 00 00 00 05 05
 79 | 0x29 | Generic long write         |   2 |    0 | 00 f0
 80 | 0x29 | Generic long write         |  12 |    0 | cb ff ff ff ff ff ff ff ff ff ff ff
 81 | 0x29 | Generic long write         |   2 |    0 | 00 80
 82 | 0x29 | Generic long write         |  16 |    0 | cc 0a 0c 0e 10 02 04 00 00 00 00 00 00 00 00 00
 83 | 0x29 | Generic long write         |   2 |    0 | 00 90
 84 | 0x29 | Generic long write         |  16 |    0 | cc 00 00 00 00 00 2e 2d 09 0b 0d 0f 01 03 00 00
 85 | 0x29 | Generic long write         |   2 |    0 | 00 a0
 86 | 0x29 | Generic long write         |  15 |    0 | cc 00 00 00 00 00 00 00 00 00 00 00 00 2e 2d
 87 | 0x29 | Generic long write         |   2 |    0 | 00 b0
 88 | 0x29 | Generic long write         |  16 |    0 | cc 0f 0d 0b 09 03 01 00 00 00 00 00 00 00 00 00
 89 | 0x29 | Generic long write         |   2 |    0 | 00 c0
 90 | 0x29 | Generic long write         |  16 |    0 | cc 00 00 00 00 00 2d 2e 10 0e 0c 0a 04 02 00 00
 91 | 0x29 | Generic long write         |   2 |    0 | 00 d0
 92 | 0x29 | Generic long write         |  15 |    0 | cc 00 00 00 00 00 00 00 00 00 00 00 00 2d 2e
 93 | 0x29 | Generic long write         |   2 |    0 | 00 80
 94 | 0x29 | Generic long write         |  13 |    0 | ce 8d 03 00 8c 03 00 8b 03 00 8a 03 00
 95 | 0x29 | Generic long write         |   2 |    0 | 00 90
 96 | 0x29 | Generic long write         |  15 |    0 | ce 00 00 00 00 00 00 00 00 00 00 00 00 00 00
 97 | 0x29 | Generic long write         |   2 |    0 | 00 a0
 98 | 0x29 | Generic long write         |  15 |    0 | ce 38 0b 85 00 8d 00 00 38 0a 85 01 8d 00 00
 99 | 0x29 | Generic long write         |   2 |    0 | 00 b0
100 | 0x29 | Generic long write         |  15 |    0 | ce 38 09 85 02 8d 00 00 38 08 85 03 8d 00 00
101 | 0x29 | Generic long write         |   2 |    0 | 00 c0
102 | 0x29 | Generic long write         |  15 |    0 | ce 38 07 85 04 8d 00 00 38 06 85 05 8d 00 00
103 | 0x29 | Generic long write         |   2 |    0 | 00 d0
104 | 0x29 | Generic long write         |  15 |    0 | ce 38 05 85 06 8d 00 00 38 04 85 07 8d 00 00
105 | 0x29 | Generic long write         |   2 |    0 | 00 80
106 | 0x29 | Generic long write         |  15 |    0 | cf 00 00 00 00 00 00 00 00 00 00 00 00 00 00
107 | 0x29 | Generic long write         |   2 |    0 | 00 90
108 | 0x29 | Generic long write         |  15 |    0 | cf 00 00 00 00 00 00 00 00 00 00 00 00 00 00
109 | 0x29 | Generic long write         |   2 |    0 | 00 a0
110 | 0x29 | Generic long write         |  15 |    0 | cf 00 00 00 00 00 00 00 00 00 00 00 00 00 00
111 | 0x29 | Generic long write         |   2 |    0 | 00 b0
112 | 0x29 | Generic long write         |  15 |    0 | cf 00 00 00 00 00 00 00 00 00 00 00 00 00 00
113 | 0x29 | Generic long write         |   2 |    0 | 00 c0
114 | 0x29 | Generic long write         |  12 |    0 | cf 01 01 20 20 00 00 01 01 00 00 00
115 | 0x29 | Generic long write         |   2 |    0 | 00 b5
116 | 0x29 | Generic long write         |   7 |    0 | c5 33 f1 ff 33 f1 ff
117 | 0x29 | Generic long write         |   2 |    0 | 00 f6
118 | 0x29 | Generic long write         |   2 |    0 | 90 1a
119 | 0x29 | Generic long write         |   2 |    0 | 00 b1
120 | 0x29 | Generic long write         |   2 |    0 | c6 05
121 | 0x29 | Generic long write         |   2 |    0 | 00 a0
122 | 0x29 | Generic long write         |  13 |    0 | d6 01 00 01 00 01 53 01 a6 01 a6 01 a6
123 | 0x29 | Generic long write         |   2 |    0 | 00 b0
124 | 0x29 | Generic long write         |  13 |    0 | d6 01 a6 01 a6 01 a6 01 a6 01 a6 01 a6
125 | 0x29 | Generic long write         |   2 |    0 | 00 c0
126 | 0x29 | Generic long write         |  13 |    0 | d6 37 11 00 6f 11 6f 6f 11 6f 6f 11 6f
127 | 0x29 | Generic long write         |   2 |    0 | 00 d0
128 | 0x29 | Generic long write         |   7 |    0 | d6 6f 11 6f 6f 11 6f
129 | 0x29 | Generic long write         |   2 |    0 | 00 e0
130 | 0x29 | Generic long write         |  13 |    0 | d6 37 11 33 37 11 37 37 11 37 37 11 37
131 | 0x29 | Generic long write         |   2 |    0 | 00 f0
132 | 0x29 | Generic long write         |   7 |    0 | d6 37 11 37 37 11 37
133 | 0x29 | Generic long write         |   2 |    0 | 81 81
134 | 0x29 | Generic long write         |   2 |    0 | 00 00
135 | 0x29 | Generic long write         |   4 |    0 | ff ff ff ff
136 | 0x29 | Generic long write         |   2 |    0 | 00 00
137 | 0x29 | Generic long write         |   2 |    0 | 35 00
138 | 0x29 | Generic long write         |   2 |    0 | 00 00
139 | 0x29 | Generic long write         |   3 |    0 | 80 80 50
140 | 0x29 | Generic long write         |   2 |    0 | 00 00
141 | 0x29 | Generic long write         |   2 |    0 | 51 00
142 | 0x29 | Generic long write         |   2 |    0 | 00 00
143 | 0x29 | Generic long write         |   2 |    0 | 53 24
144 | 0x29 | Generic long write         |   2 |    0 | 00 00
145 | 0x29 | Generic long write         |   2 |    0 | 55 03
146 | 0x05 | DCS short write, 0 param   |   2 |  120 | 11 00
147 | 0x05 | DCS short write, 0 param   |   2 |    0 | 29 00
```
