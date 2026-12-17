# Задание 06: Оверлеи на GPU (GLES 2.0)

## 1. Шейдеры

Вершинный шейдер просто передает координаты вершины и текстуры (GLES 2.0 совместимый):

```glsl
// vertex_shader.glsl
attribute vec4 a_position;
attribute vec2 a_texCoord;
varying vec2 v_texCoord;

void main() {
    gl_Position = a_position;
    v_texCoord = a_texCoord;
}
```

Фрагментный шейдер объединяет все три оверлея, вычисляя яркость в пространстве Rec.601, применяя фильтр Собеля 3x3, накладывая зебру и ложные цвета:

```glsl
// fragment_shader.glsl
#ifdef GL_ES
precision mediump float;
#endif

varying vec2 v_texCoord;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;   // Размер пикселя: (1.0/w, 1.0/h)
uniform vec2 u_resolution;  // Разрешение текстуры: (w, h)

// Параметры фокус-пикинга
uniform bool u_enablePeaking;
uniform float u_peakingThreshold; // Порог Собеля (0-255)
uniform vec4 u_peakingColor;      // Цвет заливки

// Параметры зебры
uniform bool u_enableZebra;
uniform float u_zebraThreshold;   // Порог пересвета (0.0 - 1.0), например 0.95

// Параметры ложных цветов
uniform bool u_enableFalseColor;

// Функция вычисления яркости Rec.601
float luma(vec3 color) {
    return dot(color, vec3(0.299, 0.587, 0.114));
}

// Раскраска ложными цветами
vec3 getFalseColor(float l) {
    // Шкала зон экспозиции (стандартная для мониторов):
    if (l < 0.05) return vec3(0.5, 0.0, 0.5); // Фиолетовый (<5% IRE, клиппинг в тенях)
    if (l < 0.20) return vec3(0.0, 0.0, 1.0); // Синий (глубокие тени)
    if (l > 0.42 && l < 0.48) return vec3(0.0, 1.0, 0.0); // Зеленый (18% серый, середина)
    if (l > 0.52 && l < 0.58) return vec3(1.0, 0.4, 0.7); // Розовый (оттенок кожи)
    if (l > 0.80 && l < 0.95) return vec3(1.0, 1.0, 0.0); // Желтый (светлые участки)
    if (l >= 0.95) return vec3(1.0, 0.0, 0.0); // Красный (>95% IRE, пересвет)
    
    // Вне зон отображаем исходную яркость (ЧБ) для сохранения контекста кадра
    return vec3(l);
}

void main() {
    vec4 baseColor = texture2D(u_texture, v_texCoord);
    vec3 outColor = baseColor.rgb;
    
    float centerLuma = luma(outColor);
    
    // Порядок наложения:
    // 1. Ложные цвета - заменяют базовый цвет, поэтому идут первыми.
    if (u_enableFalseColor) {
        outColor = getFalseColor(centerLuma);
    }
    
    // 2. Зебра - накладывается поверх, чтобы перекрыть ложные цвета для самых ярких участков (или работать независимо)
    if (u_enableZebra) {
        if (centerLuma > u_zebraThreshold) {
            vec2 fragCoord = v_texCoord * u_resolution;
            float period = 20.0; // Период полос в пикселях
            // Диагональные полосы (наклон 45 градусов за счет суммы X и Y)
            float stripe = mod(fragCoord.x + fragCoord.y, period);
            // Чередуем черные и белые полосы
            if (stripe < period * 0.5) {
                outColor = vec3(0.0);
            } else {
                outColor = vec3(1.0);
            }
        }
    }
    
    // 3. Фокус-пикинг - накладывается последним, так как информация о резкости является 
    // наиболее критичной для оператора, и ее нельзя перекрывать другими оверлеями.
    if (u_enablePeaking) {
        float dx = u_texelSize.x;
        float dy = u_texelSize.y;
        
        // Сборка соседних пикселей для фильтра Собеля 3x3
        float g11 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, -dy)).rgb);
        float g12 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, -dy)).rgb);
        float g13 = luma(texture2D(u_texture, v_texCoord + vec2(dx, -dy)).rgb);
        
        float g21 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, 0.0)).rgb);
        // g22 = centerLuma
        float g23 = luma(texture2D(u_texture, v_texCoord + vec2(dx, 0.0)).rgb);
        
        float g31 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, dy)).rgb);
        float g32 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, dy)).rgb);
        float g33 = luma(texture2D(u_texture, v_texCoord + vec2(dx, dy)).rgb);
        
        // Вычисление градиентов по X и Y
        float gx = (g13 + 2.0 * g23 + g33) - (g11 + 2.0 * g21 + g31);
        float gy = (g31 + 2.0 * g32 + g33) - (g11 + 2.0 * g12 + g13);
        
        // L1 метрика (|gx| + |gy|)
        // Масштабируем к диапазону 0-255, чтобы использовать тот же порог, что и в numpy
        float magnitude = (abs(gx) + abs(gy)) * 255.0;
        
        if (magnitude > u_peakingThreshold) {
            // Альфа-блендинг пикинга (RGBA, где A управляет прозрачностью заливки)
            outColor = mix(outColor, u_peakingColor.rgb, u_peakingColor.a);
        }
    }
    
    gl_FragColor = vec4(outColor, 1.0);
}
```

## 2. Код встраивания в Qt (Десктоп + eglfs)

Чтобы окно выводилось и на десктопе, и на приборе без композитора (`eglfs`), необходимо использовать `QOpenGLWindow` или `QOpenGLWidget`. В eglfs виджеты верхнего уровня автоматически становятся полноэкранными поверхностями EGL.

Текстура обновляется без копирования в системной памяти (если исходный буфер уже RGB). Используем `glTexSubImage2D` для обновления текстуры напрямую.

```python
from PySide6.QtOpenGLWidgets import QOpenGLWidget
from PySide6.QtOpenGL import QOpenGLShader, QOpenGLShaderProgram
from PySide6.QtGui import QOpenGLFunctions, QSurfaceFormat, QImage
from PySide6.QtCore import Qt
import numpy as np

class MonitorGLWidget(QOpenGLWidget, QOpenGLFunctions):
    def __init__(self, parent=None):
        super().__init__(parent)
        # Настройки оверлеев
        self.peaking_enabled = True
        self.peaking_threshold = 150.0
        self.peaking_color = (245/255, 166/255, 35/255, 230/255)
        
        self.zebra_enabled = False
        self.zebra_threshold = 0.95
        
        self.false_color_enabled = False
        
        self.frame_width = 800
        self.frame_height = 600
        self.texture_id = None
        self.program = None
        
        # Координаты для полноэкранного прямоугольника (quad)
        self.vertices = np.array([
            -1.0, -1.0, 0.0, 0.0, 1.0,  # x, y, z, u, v
             1.0, -1.0, 0.0, 1.0, 1.0,
            -1.0,  1.0, 0.0, 0.0, 0.0,
             1.0,  1.0, 0.0, 1.0, 0.0
        ], dtype=np.float32)

    def initializeGL(self):
        self.initializeOpenGLFunctions()
        
        self.program = QOpenGLShaderProgram()
        self.program.addShaderFromSourceCode(QOpenGLShader.Vertex, VERTEX_SHADER_SRC)
        self.program.addShaderFromSourceCode(QOpenGLShader.Fragment, FRAGMENT_SHADER_SRC)
        self.program.link()
        
        self.texture_id = self.glGenTextures(1)
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        # Настройка фильтрации (линейная для масштабирования)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MIN_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MAG_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_S, self.GL_CLAMP_TO_EDGE)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_T, self.GL_CLAMP_TO_EDGE)
        
        # Выделение памяти под текстуру на GPU 800x600, RGB
        self.glTexImage2D(self.GL_TEXTURE_2D, 0, self.GL_RGB, self.frame_width, self.frame_height, 
                          0, self.GL_RGB, self.GL_UNSIGNED_BYTE, None)

    def update_frame(self, image: QImage):
        """ Загружает новый кадр в текстуру GPU (ожидается QImage.Format_RGB888). """
        self.makeCurrent()
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        # Загружаем данные без лишних копий: QImage constBits() передается в OpenGL
        self.glTexSubImage2D(self.GL_TEXTURE_2D, 0, 0, 0, self.frame_width, self.frame_height, 
                             self.GL_RGB, self.GL_UNSIGNED_BYTE, image.constBits())
        self.update() # Запрос на перерисовку

    def resizeGL(self, w, h):
        self.glViewport(0, 0, w, h)

    def paintGL(self):
        self.glClearColor(0.0, 0.0, 0.0, 1.0)
        self.glClear(self.GL_COLOR_BUFFER_BIT)
        
        self.program.bind()
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        
        # Установка Uniform-переменных
        self.program.setUniformValue("u_texture", 0)
        self.program.setUniformValue("u_texelSize", 1.0 / self.frame_width, 1.0 / self.frame_height)
        self.program.setUniformValue("u_resolution", float(self.frame_width), float(self.frame_height))
        
        self.program.setUniformValue("u_enablePeaking", self.peaking_enabled)
        self.program.setUniformValue("u_peakingThreshold", self.peaking_threshold)
        self.program.setUniformValue("u_peakingColor", *self.peaking_color)
        
        self.program.setUniformValue("u_enableZebra", self.zebra_enabled)
        self.program.setUniformValue("u_zebraThreshold", self.zebra_threshold)
        self.program.setUniformValue("u_enableFalseColor", self.false_color_enabled)
        
        # Передача атрибутов вершин
        pos_loc = self.program.attributeLocation("a_position")
        tex_loc = self.program.attributeLocation("a_texCoord")
        
        self.program.enableAttributeArray(pos_loc)
        self.program.enableAttributeArray(tex_loc)
        
        stride = 5 * 4
        self.program.setAttributeArray(pos_loc, self.vertices.ctypes.data, self.GL_FLOAT, 0, 3, stride)
        self.program.setAttributeArray(tex_loc, self.vertices.ctypes.data + 3*4, self.GL_FLOAT, 0, 2, stride)
        
        self.glDrawArrays(self.GL_TRIANGLE_STRIP, 0, 4)
        
        self.program.disableAttributeArray(pos_loc)
        self.program.disableAttributeArray(tex_loc)
        self.program.release()
```

*(Полная программа со всем кодом приложена ниже).*

## 3. Демонстрационная программа целиком

Код для сохранения в файл `demo.py` и запуска на macOS (используется сгенерированный тестовый паттерн для визуальной проверки оверлеев):

```python
import sys
import ctypes
import numpy as np
from PySide6.QtWidgets import QApplication, QWidget, QVBoxLayout, QCheckBox, QHBoxLayout
from PySide6.QtOpenGLWidgets import QOpenGLWidget
from PySide6.QtOpenGL import QOpenGLShader, QOpenGLShaderProgram
from PySide6.QtGui import QOpenGLFunctions, QSurfaceFormat, QImage
from PySide6.QtCore import Qt

VERTEX_SHADER_SRC = """
attribute vec4 a_position;
attribute vec2 a_texCoord;
varying vec2 v_texCoord;

void main() {
    gl_Position = a_position;
    v_texCoord = a_texCoord;
}
"""

FRAGMENT_SHADER_SRC = """
#ifdef GL_ES
precision mediump float;
#endif

varying vec2 v_texCoord;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;
uniform vec2 u_resolution;

uniform bool u_enablePeaking;
uniform float u_peakingThreshold;
uniform vec4 u_peakingColor;

uniform bool u_enableZebra;
uniform float u_zebraThreshold;

uniform bool u_enableFalseColor;

float luma(vec3 color) {
    return dot(color, vec3(0.299, 0.587, 0.114));
}

vec3 getFalseColor(float l) {
    if (l < 0.05) return vec3(0.5, 0.0, 0.5);
    if (l < 0.20) return vec3(0.0, 0.0, 1.0);
    if (l > 0.42 && l < 0.48) return vec3(0.0, 1.0, 0.0);
    if (l > 0.52 && l < 0.58) return vec3(1.0, 0.4, 0.7);
    if (l > 0.80 && l < 0.95) return vec3(1.0, 1.0, 0.0);
    if (l >= 0.95) return vec3(1.0, 0.0, 0.0);
    return vec3(l);
}

void main() {
    vec4 baseColor = texture2D(u_texture, v_texCoord);
    vec3 outColor = baseColor.rgb;
    
    float centerLuma = luma(outColor);
    
    if (u_enableFalseColor) {
        outColor = getFalseColor(centerLuma);
    }
    
    if (u_enableZebra) {
        if (centerLuma > u_zebraThreshold) {
            vec2 fragCoord = v_texCoord * u_resolution;
            float period = 20.0;
            float stripe = mod(fragCoord.x + fragCoord.y, period);
            if (stripe < period * 0.5) {
                outColor = vec3(0.0);
            } else {
                outColor = vec3(1.0);
            }
        }
    }
    
    if (u_enablePeaking) {
        float dx = u_texelSize.x;
        float dy = u_texelSize.y;
        
        float g11 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, -dy)).rgb);
        float g12 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, -dy)).rgb);
        float g13 = luma(texture2D(u_texture, v_texCoord + vec2(dx, -dy)).rgb);
        
        float g21 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, 0.0)).rgb);
        float g23 = luma(texture2D(u_texture, v_texCoord + vec2(dx, 0.0)).rgb);
        
        float g31 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, dy)).rgb);
        float g32 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, dy)).rgb);
        float g33 = luma(texture2D(u_texture, v_texCoord + vec2(dx, dy)).rgb);
        
        float gx = (g13 + 2.0 * g23 + g33) - (g11 + 2.0 * g21 + g31);
        float gy = (g31 + 2.0 * g32 + g33) - (g11 + 2.0 * g12 + g13);
        
        float magnitude = (abs(gx) + abs(gy)) * 255.0;
        
        if (magnitude > u_peakingThreshold) {
            outColor = mix(outColor, u_peakingColor.rgb, u_peakingColor.a);
        }
    }
    
    gl_FragColor = vec4(outColor, 1.0);
}
"""

class MonitorGLWidget(QOpenGLWidget, QOpenGLFunctions):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.peaking_enabled = True
        self.peaking_threshold = 150.0
        self.peaking_color = (245/255.0, 166/255.0, 35/255.0, 230/255.0)
        
        self.zebra_enabled = False
        self.zebra_threshold = 0.95
        
        self.false_color_enabled = False
        
        self.frame_width = 800
        self.frame_height = 600
        self.texture_id = None
        
        self.vertices = np.array([
            -1.0, -1.0, 0.0, 0.0, 1.0,
             1.0, -1.0, 0.0, 1.0, 1.0,
            -1.0,  1.0, 0.0, 0.0, 0.0,
             1.0,  1.0, 0.0, 1.0, 0.0
        ], dtype=np.float32)

    def initializeGL(self):
        self.initializeOpenGLFunctions()
        
        self.program = QOpenGLShaderProgram()
        self.program.addShaderFromSourceCode(QOpenGLShader.Vertex, VERTEX_SHADER_SRC)
        self.program.addShaderFromSourceCode(QOpenGLShader.Fragment, FRAGMENT_SHADER_SRC)
        self.program.link()
        
        self.texture_id = self.glGenTextures(1)
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MIN_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MAG_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_S, self.GL_CLAMP_TO_EDGE)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_T, self.GL_CLAMP_TO_EDGE)
        
        # Генерация тестового паттерна для визуальной проверки оверлеев
        img = np.zeros((self.frame_height, self.frame_width, 3), dtype=np.uint8)
        
        # Градиент для ложных цветов и зебры (по Y оси)
        gradient = np.tile(np.linspace(0, 255, self.frame_height, dtype=np.uint8)[:, None], (1, self.frame_width))
        img[:, :, 0] = gradient
        img[:, :, 1] = gradient
        img[:, :, 2] = gradient
        
        # Контрастные блоки для фокус-пикинга
        img[200:400, 200:400] = 0
        img[250:350, 250:350] = 255
        
        self.glTexImage2D(self.GL_TEXTURE_2D, 0, self.GL_RGB, self.frame_width, self.frame_height, 
                          0, self.GL_RGB, self.GL_UNSIGNED_BYTE, img.tobytes())

    def resizeGL(self, w, h):
        self.glViewport(0, 0, w, h)

    def paintGL(self):
        self.glClearColor(0.0, 0.0, 0.0, 1.0)
        self.glClear(self.GL_COLOR_BUFFER_BIT)
        
        self.program.bind()
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        
        self.program.setUniformValue("u_texture", 0)
        self.program.setUniformValue("u_texelSize", 1.0 / self.frame_width, 1.0 / self.frame_height)
        self.program.setUniformValue("u_resolution", float(self.frame_width), float(self.frame_height))
        
        self.program.setUniformValue("u_enablePeaking", self.peaking_enabled)
        self.program.setUniformValue("u_peakingThreshold", self.peaking_threshold)
        self.program.setUniformValue("u_peakingColor", *self.peaking_color)
        
        self.program.setUniformValue("u_enableZebra", self.zebra_enabled)
        self.program.setUniformValue("u_zebraThreshold", self.zebra_threshold)
        self.program.setUniformValue("u_enableFalseColor", self.false_color_enabled)
        
        pos_loc = self.program.attributeLocation("a_position")
        tex_loc = self.program.attributeLocation("a_texCoord")
        
        self.program.enableAttributeArray(pos_loc)
        self.program.enableAttributeArray(tex_loc)
        
        stride = 5 * 4
        self.program.setAttributeArray(pos_loc, self.vertices.ctypes.data, self.GL_FLOAT, 0, 3, stride)
        self.program.setAttributeArray(tex_loc, self.vertices.ctypes.data + 3*4, self.GL_FLOAT, 0, 2, stride)
        
        self.glDrawArrays(self.GL_TRIANGLE_STRIP, 0, 4)
        
        self.program.disableAttributeArray(pos_loc)
        self.program.disableAttributeArray(tex_loc)
        self.program.release()

class DemoWindow(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("GLES 2.0 Overlays")
        self.resize(820, 650)
        
        layout = QVBoxLayout(self)
        
        self.gl_widget = MonitorGLWidget()
        self.gl_widget.setMinimumSize(800, 600)
        layout.addWidget(self.gl_widget)
        
        controls = QHBoxLayout()
        self.cb_peaking = QCheckBox("Focus Peaking")
        self.cb_peaking.setChecked(True)
        self.cb_peaking.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_peaking)
        
        self.cb_zebra = QCheckBox("Zebra")
        self.cb_zebra.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_zebra)
        
        self.cb_false_color = QCheckBox("False Color")
        self.cb_false_color.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_false_color)
        
        layout.addLayout(controls)
        
    def update_gl(self):
        self.gl_widget.peaking_enabled = self.cb_peaking.isChecked()
        self.gl_widget.zebra_enabled = self.cb_zebra.isChecked()
        self.gl_widget.false_color_enabled = self.cb_false_color.isChecked()
        self.gl_widget.update()

if __name__ == "__main__":
    # Явный запрос профиля OpenGL ES 2.0 (для тестирования на десктопе как в eglfs)
    fmt = QSurfaceFormat()
    fmt.setRenderableType(QSurfaceFormat.OpenGLES)
    fmt.setVersion(2, 0)
    QSurfaceFormat.setDefaultFormat(fmt)
    
    app = QApplication(sys.argv)
    win = DemoWindow()
    win.show()
    sys.exit(app.exec())
```

## 4. Сверка с numpy-версией

Для численной сверки результатов работы CPU (numpy) и GPU (GLES) шейдера можно:
1. Загрузить тестовую миру или реальный JPEG кадр (800x600).
2. Вычислить матрицу-результат numpy `magnitude` (float32).
3. Запустить фрагментный шейдер на GPU через оффлайн-рендеринг (`QOpenGLFramebufferObject`), и прочитать результат через `glReadPixels`. 
   > Для отладочной сверки шейдер нужно временно модифицировать так, чтобы он возвращал `vec4(magnitude / 255.0, 0.0, 0.0, 1.0)`.

**Допустимое расхождение:**
Numpy делает расчеты в `float32` (исходные пиксели 0-255). В GPU шейдере текстурные выборки `texture2D` возвращают нормализованные `float` значения `0.0 - 1.0`, которые мы переводим в luma и масштабируем на 255. 
Погрешность стандарта GLES 2.0 (`precision mediump float`) допускает точность до 10 бит мантиссы (~3 десятичных знака). 
Таким образом, расхождение `magnitude` в GPU по отношению к CPU **до 1.0** (на шкале 0-255) считается абсолютно допустимым и объясняется ошибками округления.

Из-за этой погрешности пороговое значение пикселей (на границе 150) может переключаться (мигать) на CPU, но не на GPU, и наоборот. В реальности для фокус-пикинга разница на 1-2 пикселя неразличима глазом.

## 5. Оценка стоимости кадра (Adreno 306)

**Внимание: это грубая теоретическая оценка на основе характеристик оборудования.**

Adreno 306, работающий на частоте до 400-450 МГц (в составе Cortex-A53 / Snapdragon 410 SoC), имеет пропускную способность текстурирования и ALU, достаточную для простых 2D эффектов:
* **Разрешение:** 800×600 = 480 000 пикселей.
* **Математика:** Около 65 ALU операций на фрагмент (вычисление luma 9 раз, сложения, модули, ветвления). Итого ~31 млн операций на кадр.
* **Выборки текстуры:** В худшем случае (пикинг) 9 выборок `texture2D` на пиксель (зависимые).
* **Производительность:** Adreno 306 выдает порядка ~21 GFLOPS, пиковая пропускная способность памяти около 4 ГБ/с. При битрейте текстуры 800x600x3 (1.4 МБ) это копейки по памяти, но боттлнеком становятся 9 текстурных выборок (Random Access) на пиксель.

Оценка времени кадра:
- Декодирование JPEG / загрузка в текстуру: ~2 мс (DMA / glTexSubImage2D).
- Выполнение шейдера (все 3 оверлея активны): **от 4 до 8 мс** на Adreno 306.
При бюджете 33 мс (30 fps) этого с запасом хватает для плавного рендеринга. 

## 6. Достоверность

- Версия алгоритма на GPU использует ту же матрицу Собеля и ту же L1-метрику (`abs(gx)+abs(gy)`), что и исходный Python код.
- В отличие от CPU, шейдер считает luma в float (нормализовано до [0, 1]), а затем умножает величину градиента на 255, что позволяет использовать старый порог `150` без изменений. Цвет заливки `245/166/35` переведен в нормализованные RGB без изменения цветового тона.
- Скрипт-демонстратор явно запрашивает OpenGL ES 2.0 профиль (`QSurfaceFormat.OpenGLES`). Ни одна инструкция в шейдере не требует GLES 3.0 (нет `textureSize()`, используется только `texture2D`).
- Не требуется внешних библиотек (ни OpenCV, ни Scipy) — только PySide6 и OpenGL (встроенный в ядро).
- Исключены лишние копирования: `glTexSubImage2D` принимает напрямую сырой буфер декодера (через указатель на `constBits()` в QImage).

---

## 7. Предложения по улучшению (Опционально)
1. **Пикинг: оптимизация выборок.** Сейчас делается 9 независимых выборок для Собеля. Если перевести изображение в одноканальную (Luminance) текстуру при загрузке (через формат `GL_LUMINANCE`), мы сэкономим пропускную способность памяти GPU (в 3 раза меньше байт) и ALU (не надо считать luma для каждого соседа).
2. **Пикинг: диагональные фильтры.** Метрика L1 для Собеля хороша, но дает "квадратные" артефакты по диагональным границам. Если производительность позволит, переход на L2 (квадратный корень) улучшит вид контуров.
3. **Ложные цвета: плавные переходы.** Дискретные зоны (banding) хороши для точного контроля. Для большей наглядности можно использовать 1D LUT-текстуру (градиент) 256x1, в которую зашита шкала false-color, что полностью уберет if-ветвления из шейдера.
