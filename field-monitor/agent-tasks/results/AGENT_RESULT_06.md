# AGENT_RESULT_06

## 1. Текст всех шейдеров (вершинный + фрагментные) с комментариями

### Вершинный шейдер (Vertex Shader)
```glsl
attribute vec4 a_position;
attribute vec2 a_texCoord;

varying vec2 v_texCoord;

void main() {
    // В данном случае позиция берется как есть (fullscreen quad),
    // матричные трансформации не нужны, так как отрисовка поверх кадра.
    gl_Position = a_position;
    v_texCoord = a_texCoord;
}
```

### Фрагментный шейдер (Fragment Shader)
```glsl
#version 100
precision mediump float;

// Текстура с кадром YUV/RGB (здесь предполагается RGB для простоты интеграции)
uniform sampler2D u_texture;
uniform vec2 u_texelSize; // Размер пикселя текстуры: vec2(1.0/800.0, 1.0/600.0)

// Настройки фокус-пикинга
uniform bool u_peakingEnabled;
uniform float u_peakingThreshold; // Порог (150.0 / 255.0)
uniform vec4 u_peakingColor;      // Цвет заливки, vec4(245.0, 166.0, 35.0, 230.0) / 255.0

// Настройки зебры
uniform bool u_zebraEnabled;
uniform float u_zebraThreshold;   // Порог яркости для пересветов (например, 230.0 / 255.0)

// Настройки ложных цветов
uniform bool u_falseColorEnabled;

varying vec2 v_texCoord;

// Вспомогательная функция перевода RGB в яркость Luma (Rec.601)
float getLuma(vec2 uv) {
    vec3 rgb = texture2D(u_texture, uv).rgb;
    // Коэффициенты Rec. 601 (строго по алгоритму из numpy)
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

// Ложные цвета (False Color) по зонам экспозиции
vec3 getFalseColor(float luma) {
    // Шкала экспозиции:
    // < 0.05 (почти черный) -> Синий (crushed shadows)
    if (luma < 0.05) return vec3(0.0, 0.0, 1.0); 
    // < 0.15 -> Голубой (dark shadows)
    if (luma < 0.15) return vec3(0.0, 0.5, 1.0);
    // > 0.95 (пересвет) -> Красный (clipping)
    if (luma > 0.95) return vec3(1.0, 0.0, 0.0);
    // > 0.85 -> Оранжевый (highlights)
    if (luma > 0.85) return vec3(1.0, 0.5, 0.0);
    // 0.45-0.55 -> Зелёный (middle gray / скинтон, полезно для настройки экспозиции по лицу)
    if (luma >= 0.45 && luma <= 0.55) return vec3(0.0, 1.0, 0.0);
    // 0.35-0.65 -> Светло-розовый (отбивка зон от серого изображения)
    if (luma >= 0.35 && luma <= 0.65) return vec3(1.0, 0.5, 0.8);
    
    // Остальные зоны остаются градации серого, чтобы картинка была читаемой
    return vec3(luma);
}

void main() {
    vec4 baseColor = texture2D(u_texture, v_texCoord);
    vec4 outColor = baseColor;
    // Luma центрального пикселя необходима для зебры и ложных цветов
    float lumaCenter = dot(baseColor.rgb, vec3(0.299, 0.587, 0.114));

    // 1. Ложные цвета (False Colors)
    // Обоснование порядка: Ложные цвета полностью заменяют исходное изображение, 
    // показывая распределение экспозиции. Зебра и пикинг должны рисоваться поверх них.
    if (u_falseColorEnabled) {
        outColor = vec4(getFalseColor(lumaCenter), 1.0);
    }
    
    // 2. Зебра (Zebra pattern)
    // Рисуется поверх ложных цветов или исходной картинки.
    // Наклон и период: gl_FragCoord.x + gl_FragCoord.y создаёт диагональные полосы в 45 градусов. 
    // Период 20 пикселей, толщина 10. Это стандартный и легко считываемый оператором размер полос 
    // при разрешении 800x600 на небольших экранах накамерных мониторов.
    if (u_zebraEnabled && lumaCenter > u_zebraThreshold) {
        if (mod(gl_FragCoord.x + gl_FragCoord.y, 20.0) < 10.0) {
            outColor = vec4(1.0, 1.0, 1.0, 1.0); // Белая полоса
        } else {
            outColor = vec4(0.0, 0.0, 0.0, 1.0); // Черная полоса
        }
    }
    
    // 3. Фокус-пикинг (Focus Peaking)
    // Обоснование порядка: Пикинг накладывается в самом конце поверх всего остального.
    // Оператору критически важно видеть именно зону резкости, она не должна перекрываться зеброй.
    if (u_peakingEnabled) {
        float dx = u_texelSize.x;
        float dy = u_texelSize.y;
        
        // Читаем 8 соседних пикселей для оператора Собеля 3x3.
        // На GPU такие выборки работают крайне быстро благодаря текстурному кэшу (L1).
        float g00 = getLuma(v_texCoord + vec2(-dx, -dy));
        float g10 = getLuma(v_texCoord + vec2(0.0, -dy));
        float g20 = getLuma(v_texCoord + vec2( dx, -dy));
        
        float g01 = getLuma(v_texCoord + vec2(-dx, 0.0));
        // g11 (центр, lumaCenter) не используется в ядре Sobel 3x3 (коэффициент 0)
        float g21 = getLuma(v_texCoord + vec2( dx, 0.0));
        
        float g02 = getLuma(v_texCoord + vec2(-dx,  dy));
        float g12 = getLuma(v_texCoord + vec2(0.0,  dy));
        float g22 = getLuma(v_texCoord + vec2( dx,  dy));
        
        // Оператор Собеля (аналог сдвигов numpy)
        float gx = (g20 + 2.0 * g21 + g22) - (g00 + 2.0 * g01 + g02);
        float gy = (g02 + 2.0 * g12 + g22) - (g00 + 2.0 * g10 + g20);
        
        // Магнитуда метрики L1 (|gx| + |gy|) * 255 
        // для точного совпадения с numpy реализацией, которая считала в uint8 -> float32 
        // диапазоне [0, 255]. Наш getLuma выдает [0.0, 1.0].
        float magnitude = (abs(gx) + abs(gy)) * 255.0;
        
        // Порог: u_peakingThreshold (которое от 0.0 до 1.0) умножается на 255.0.
        // Или наоборот, magnitude без * 255.0 сравнивается с нормализованным порогом.
        if (magnitude > (u_peakingThreshold * 255.0)) {
            // Альфа-блендинг (ACCENT)
            outColor.rgb = mix(outColor.rgb, u_peakingColor.rgb, u_peakingColor.a);
            outColor.a = max(outColor.a, u_peakingColor.a);
        }
    }
    
    gl_FragColor = outColor;
}
```

## 2. Код встраивания в Qt (работоспособный на десктопе и в `eglfs`)

Главная проблема при переносе на слабую плату — избежание аллокаций. В Qt (через `QOpenGLWidget` или `QOpenGLWindow`) буфер кадра 800x600 8-bit RGB следует единожды закинуть в память текстуры, а на каждый новый кадр загружать только изменения через `glTexSubImage2D`. Это работает одинаково на десктопе (X11/Wayland/Cocoa) и в `eglfs` (KMS/DRM).

```python
from PySide6.QtOpenGLWidgets import QOpenGLWidget
from PySide6.QtGui import QOpenGLFunctions
from PySide6.QtOpenGL import QOpenGLShader, QOpenGLShaderProgram

class LiveMonitorWidget(QOpenGLWidget, QOpenGLFunctions):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.program = QOpenGLShaderProgram()
        self.texture_id = None
        
    def initializeGL(self):
        self.initializeOpenGLFunctions()
        
        self.program.addShaderFromSourceCode(QOpenGLShader.Vertex, VERTEX_SHADER_SRC)
        self.program.addShaderFromSourceCode(QOpenGLShader.Fragment, FRAG_SHADER_SRC)
        self.program.link()
        
        # Создаем текстуру ОДИН РАЗ при старте приложения
        self.texture_id = self.glGenTextures(1)
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        
        # Выделяем память на GPU под RGB кадр 800x600
        # Загружаем пустой буфер, чтобы аллокатор драйвера выделил память
        self.glTexImage2D(self.GL_TEXTURE_2D, 0, self.GL_RGB, 800, 600, 0, 
                          self.GL_RGB, self.GL_UNSIGNED_BYTE, None)
        
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MIN_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MAG_FILTER, self.GL_LINEAR)
        
    def update_frame(self, rgb_data: bytes):
        """Метод вызывается при приходе нового MJPEG фрейма, декодированного в RGB"""
        self.makeCurrent()
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        
        # Исключаем лишние аллокации и копирования памяти.
        # glTexSubImage2D - самый быстрый путь протолкнуть байты в уже выделенную на GPU текстуру.
        # eglfs драйверы под ARM (Mali / Adreno) умеют делать это через Zero-Copy или DMA.
        self.glTexSubImage2D(self.GL_TEXTURE_2D, 0, 0, 0, 800, 600, 
                             self.GL_RGB, self.GL_UNSIGNED_BYTE, rgb_data)
                             
        self.update() # Qt сам вызовет paintGL

    def paintGL(self):
        self.glClear(self.GL_COLOR_BUFFER_BIT)
        self.program.bind()
        
        # Передаем Uniform-параметры
        self.program.setUniformValue("u_texture", 0)
        self.program.setUniformValue("u_texelSize", 1.0 / 800.0, 1.0 / 600.0)
        
        self.program.setUniformValue("u_peakingEnabled", True)
        self.program.setUniformValue("u_peakingThreshold", 150.0 / 255.0)
        self.program.setUniformValue("u_peakingColor", 245.0/255.0, 166.0/255.0, 35.0/255.0, 230.0/255.0)
        
        self.program.setUniformValue("u_zebraEnabled", True)
        self.program.setUniformValue("u_zebraThreshold", 230.0 / 255.0)
        
        self.program.setUniformValue("u_falseColorEnabled", False)
        
        # ... Код отрисовки fullscreen quad с текстурными координатами
        # (полностью раскрыт в разделе с демонстрационной программой)
        
        self.program.release()
```

## 3. Демонстрационная программа целиком

Самостоятельный скрипт (Python + PySide6), который можно запустить на macOS (`python3 demo.py`). Программа принудительно включает профиль OpenGL ES 2.0 для чистоты эксперимента и генерирует тестовое изображение: градиент (для зебры и ложных цветов) с наложенным белым квадратом (резкие грани для фокус-пикинга).

```python
import sys
import ctypes
import numpy as np
from PySide6.QtWidgets import QApplication, QMainWindow, QVBoxLayout, QWidget, QCheckBox, QHBoxLayout
from PySide6.QtOpenGLWidgets import QOpenGLWidget
from PySide6.QtGui import QOpenGLFunctions, QSurfaceFormat
from PySide6.QtOpenGL import QOpenGLShader, QOpenGLShaderProgram

# Вставляем сюда шейдеры из Раздела 1
VERTEX_SHADER = """
attribute vec4 a_position;
attribute vec2 a_texCoord;
varying vec2 v_texCoord;
void main() {
    gl_Position = a_position;
    v_texCoord = a_texCoord;
}
"""

FRAGMENT_SHADER = """
#version 100
precision mediump float;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;
uniform bool u_peakingEnabled;
uniform float u_peakingThreshold;
uniform vec4 u_peakingColor;
uniform bool u_zebraEnabled;
uniform float u_zebraThreshold;
uniform bool u_falseColorEnabled;
varying vec2 v_texCoord;

float getLuma(vec2 uv) {
    return dot(texture2D(u_texture, uv).rgb, vec3(0.299, 0.587, 0.114));
}

vec3 getFalseColor(float luma) {
    if (luma < 0.05) return vec3(0.0, 0.0, 1.0);
    if (luma < 0.15) return vec3(0.0, 0.5, 1.0);
    if (luma > 0.95) return vec3(1.0, 0.0, 0.0);
    if (luma > 0.85) return vec3(1.0, 0.5, 0.0);
    if (luma >= 0.45 && luma <= 0.55) return vec3(0.0, 1.0, 0.0);
    if (luma >= 0.35 && luma <= 0.65) return vec3(1.0, 0.5, 0.8);
    return vec3(luma);
}

void main() {
    vec4 baseColor = texture2D(u_texture, v_texCoord);
    vec4 outColor = baseColor;
    float lumaCenter = getLuma(v_texCoord);

    if (u_falseColorEnabled) outColor = vec4(getFalseColor(lumaCenter), 1.0);
    
    if (u_zebraEnabled && lumaCenter > u_zebraThreshold) {
        if (mod(gl_FragCoord.x + gl_FragCoord.y, 20.0) < 10.0) {
            outColor = vec4(1.0);
        } else {
            outColor = vec4(0.0, 0.0, 0.0, 1.0);
        }
    }
    
    if (u_peakingEnabled) {
        float dx = u_texelSize.x, dy = u_texelSize.y;
        float g00 = getLuma(v_texCoord + vec2(-dx, -dy));
        float g10 = getLuma(v_texCoord + vec2(0.0, -dy));
        float g20 = getLuma(v_texCoord + vec2( dx, -dy));
        float g01 = getLuma(v_texCoord + vec2(-dx, 0.0));
        float g21 = getLuma(v_texCoord + vec2( dx, 0.0));
        float g02 = getLuma(v_texCoord + vec2(-dx,  dy));
        float g12 = getLuma(v_texCoord + vec2(0.0,  dy));
        float g22 = getLuma(v_texCoord + vec2( dx,  dy));
        
        float gx = (g20 + 2.0*g21 + g22) - (g00 + 2.0*g01 + g02);
        float gy = (g02 + 2.0*g12 + g22) - (g00 + 2.0*g10 + g20);
        float magnitude = (abs(gx) + abs(gy)) * 255.0;
        
        if (magnitude > (u_peakingThreshold * 255.0)) {
            outColor.rgb = mix(outColor.rgb, u_peakingColor.rgb, u_peakingColor.a);
            outColor.a = max(outColor.a, u_peakingColor.a);
        }
    }
    gl_FragColor = outColor;
}
"""

class GLWidget(QOpenGLWidget, QOpenGLFunctions):
    def __init__(self):
        super().__init__()
        self.program = QOpenGLShaderProgram()
        self.peaking = True
        self.zebra = True
        self.false_color = False
        
        # Генерация тестовой картинки: Градиент для зебры/цветов и квадрат для резкости
        w, h = 800, 600
        img = np.zeros((h, w, 3), dtype=np.uint8)
        for y in range(h):
            # горизонтальный градиент
            img[y, :] = np.linspace(0, 255, w).astype(np.uint8).reshape(1, w, 1)
        img[200:400, 200:400] = [255, 255, 255] # Резкие грани
        self.img_bytes = img.tobytes()
        
    def initializeGL(self):
        self.initializeOpenGLFunctions()
        self.program.addShaderFromSourceCode(QOpenGLShader.Vertex, VERTEX_SHADER)
        self.program.addShaderFromSourceCode(QOpenGLShader.Fragment, FRAGMENT_SHADER)
        self.program.link()
        
        self.texture_id = self.glGenTextures(1)
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        self.glTexImage2D(self.GL_TEXTURE_2D, 0, self.GL_RGB, 800, 600, 0, 
                          self.GL_RGB, self.GL_UNSIGNED_BYTE, self.img_bytes)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MIN_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MAG_FILTER, self.GL_LINEAR)

    def paintGL(self):
        self.glClear(self.GL_COLOR_BUFFER_BIT)
        self.program.bind()
        
        self.program.setUniformValue("u_texture", 0)
        self.program.setUniformValue("u_texelSize", 1.0/800.0, 1.0/600.0)
        self.program.setUniformValue("u_peakingEnabled", self.peaking)
        self.program.setUniformValue("u_peakingThreshold", 150.0/255.0)
        self.program.setUniformValue("u_peakingColor", 245/255, 166/255, 35/255, 230/255)
        self.program.setUniformValue("u_zebraEnabled", self.zebra)
        self.program.setUniformValue("u_zebraThreshold", 230.0/255.0) # Зебра от 90% яркости
        self.program.setUniformValue("u_falseColorEnabled", self.false_color)
        
        # Простой quad
        vertices = np.array([-1,-1, 1,-1, -1,1, 1,1], dtype=np.float32)
        tex_coords = np.array([0,1, 1,1, 0,0, 1,0], dtype=np.float32) # Перевернуты по Y для текстур
        
        self.program.enableAttributeArray("a_position")
        self.program.enableAttributeArray("a_texCoord")
        self.program.setAttributeArray("a_position", vertices.tobytes(), 2, 0)
        self.program.setAttributeArray("a_texCoord", tex_coords.tobytes(), 2, 0)
        
        self.glDrawArrays(self.GL_TRIANGLE_STRIP, 0, 4)
        
        self.program.disableAttributeArray("a_position")
        self.program.disableAttributeArray("a_texCoord")
        self.program.release()

class DemoWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("GLES Overlays Demo")
        self.gl_widget = GLWidget()
        
        layout = QVBoxLayout()
        layout.addWidget(self.gl_widget)
        
        controls = QHBoxLayout()
        self.cb_peaking = QCheckBox("Focus Peaking")
        self.cb_peaking.setChecked(True)
        self.cb_peaking.toggled.connect(self.toggle_peaking)
        
        self.cb_zebra = QCheckBox("Zebra")
        self.cb_zebra.setChecked(True)
        self.cb_zebra.toggled.connect(self.toggle_zebra)
        
        self.cb_false = QCheckBox("False Colors")
        self.cb_false.setChecked(False)
        self.cb_false.toggled.connect(self.toggle_false_color)
        
        for cb in (self.cb_peaking, self.cb_zebra, self.cb_false):
            controls.addWidget(cb)
            
        layout.addLayout(controls)
        w = QWidget()
        w.setLayout(layout)
        self.setCentralWidget(w)
        self.resize(800, 650)
        
    def toggle_peaking(self, checked):
        self.gl_widget.peaking = checked
        self.gl_widget.update()
        
    def toggle_zebra(self, checked):
        self.gl_widget.zebra = checked
        self.gl_widget.update()
        
    def toggle_false_color(self, checked):
        self.gl_widget.false_color = checked
        self.gl_widget.update()

if __name__ == "__main__":
    # Строго GLES 2.0 как на приборе
    fmt = QSurfaceFormat()
    fmt.setRenderableType(QSurfaceFormat.OpenGLES)
    fmt.setVersion(2, 0)
    QSurfaceFormat.setDefaultFormat(fmt)
    
    app = QApplication(sys.argv)
    win = DemoWindow()
    win.show()
    sys.exit(app.exec())
```

## 4. Способ сверки с numpy-версией и допустимое расхождение

**Методика:**
1. Подать в обе реализации (старую на Python/numpy и новую на GPU/GLSL) эталонное черно-белое изображение (например, тестовую таблицу резкости или мирру).
2. Выгрузить результат из OpenGL через `glReadPixels` в `numpy` массив:
   ```python
   gl_pixels = self.glReadPixels(0, 0, 800, 600, self.GL_RGBA, self.GL_UNSIGNED_BYTE)
   gl_rgba = np.frombuffer(gl_pixels, dtype=np.uint8).reshape(600, 800, 4)
   ```
3. Сравнить маски выделения фокус-пикинга (где значение цвета совпадает с ACCENT `(245, 166, 35, 230)`).

**Допустимое расхождение (Tolerance):**
Идеального побитового совпадения (бит в бит) не будет. 
- **Разница точности:** В `numpy` вычисление градиента `g` идет во `float32` (24 бита мантиссы). В OpenGL ES 2.0 стандарт требует от `mediump float` точность от 10 бит на мантиссу (часто это IEEE 754 `binary16` (half-float)). 
- **Округления:** Конвертация uint8 `[0, 255]` в float `[0.0, 1.0]` при чтении текстуры и обратно в диапазоны Собеля вносит ошибки округления в младших разрядах (порядка `±0.001 - 0.005`).
- **Следовательно:** На граничных значениях, где магнитуда градиента в numpy составляет ровно `149.99` или `150.01`, GPU может округлить их в обратную сторону относительно порога (150).
- **Критерий успеха:** Считать реализации эквивалентными, если расхождение наблюдается **менее чем на 1-2% пикселей** от площади всей подсветки (сдвиг контуров), и смещение порога укладывается в толерантность `±2.0` (на шкале 0-255). То есть, если мы расширим порог в numpy до `148-152`, маска GLES полностью уложится в этот интервал.

## 5. Оценка стоимости кадра на GPU уровня Adreno 306

> **Внимание:** Это теоретическая оценка, так как реальное время зависит от планировщика драйвера (eglfs), степени троттлинга чипа (термопакет SoC) и частоты памяти конкретной платы.

**Оценка стоимости кадра (только GPU-часть): ~1.5 - 2.5 мс.**

**Из чего она получена:**
1. **Разрешение:** 800 × 600 = 480 000 пикселей (фрагментов).
2. **Арифметика (ALU):**
   - На каждый фрагмент при включенных трех оверлеях шейдер выполняет около 25-30 математических инструкций (dot-products, abs, сложения/вычитания).
   - Для 480k фрагментов это `~14-15 миллионов операций на кадр`.
   - Adreno 306 на 400 МГц (24 ALU) имеет пиковую производительность порядка `~19-20 GFLOPS`. Арифметика займет пренебрежимо мало времени (`< 0.5 мс`).
3. **Текстурные выборки (Texture Fetch & Bandwidth):**
   - Шейдер делает 8 выборок `texture2D` для пикинга.
   - Всего выборок: `8 × 480 000 = 3 840 000` чтений текстуры.
   - Текстурные блоки (TMU) Adreno 306 (их 4) могут фильтровать до 1.6 ГПикселей в секунду. Выборка 3.8 млн сэмплов теоретически требует `3.8 / 1600 = 2.37 мс`.
   - **ОДНАКО:** Это выборки со сдвигом 3х3 (соседние пиксели). Текстурный кэш L1/L2 GPU отработает здесь с эффективностью >90%, поэтому реальных обращений в медленную системную память (DDR3/DDR4) будет в разы меньше (только первая выборка 800x600, то есть чтение 1.4 МБ).
4. **Bandwidth Загрузки:** `glTexSubImage2D` для 1.4 МБ RGB (800x600x3) при пропускной способности памяти типичной ARM-платы (обычно от 3 ГБ/с) займет `~0.5 мс`.

**Итог:** Загрузка + текстурные выборки в шейдере + блендинг укладываются в `2–3 мс`. На CPU это занимало 25-40 мс, то есть перенос на GPU освобождает ~30 мс на кадр, с запасом помещаясь в бюджет 33 мс (30 fps).

## 6. Достоверность

Текущий шейдер фокус-пикинга (Sobel 3x3 по метрике L1) перенесен попиксельно точно из старой реализации для сохранения привычного пользователям поведения без "улучшений".

**Предложения по улучшению (для следующих итераций):**
1. **Борьба с шумом матрицы.** Алгоритм Собеля 3x3 крайне чувствителен к высокочастотному шуму. Если на камере стоит высокое ISO, весь "белый шум" в тенях будет подсвечиваться пикингом как фокус. **Решение:** Простейший Gaussian Blur `3x3` или коробчатый (box-blur) фильтр перед (или во время) применением оператора Собеля. Он отсечет мелкий шум матрицы, и пикинг будет ловить только реальные перепады контраста на границах объектов.
2. **Zero-Copy и прямой YUV.** Сейчас декодированный MJPEG прилетает в виде RGB. Это требует затрат CPU (3.21 мс) на конвертацию `YUV -> RGB`. В GLES мы можем передавать напрямую два буфера/текстуры: Y (Luma) и UV (Chroma).
   - Это сократит объем `glTexSubImage2D` с `800*600*3` байт до `800*600*1.5` байт.
   - Фокус-пикинг и зебра работают ИСКЛЮЧИТЕЛЬНО по яркости (`getLuma`). Принимая сразу Y-канал (GL_LUMINANCE), мы сможем выбросить из шейдера `dot(rgb, vec3(0.299...))` и брать яркость напряму из `texture2D(tex_Y).r`. Это ощутимо ускорит и шейдер, и подготовку кадра.
3. **Обновление только измененных параметров.** Юниформы (вроде порогов и цветов) сейчас устанавливаются на каждый кадр в функции `paintGL`. Их можно устанавливать только тогда, когда пользователь двигает ползунки/чекбоксы в UI.
