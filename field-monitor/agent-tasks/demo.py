import sys
import numpy as np
from PySide6.QtWidgets import QApplication, QWidget, QVBoxLayout, QCheckBox, QSlider, QLabel, QHBoxLayout
from PySide6.QtOpenGLWidgets import QOpenGLWidget
from PySide6.QtGui import QImage, QOpenGLFunctions, QSurfaceFormat
from PySide6.QtCore import Qt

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
#ifdef GL_ES
precision mediump float;
#endif

varying vec2 v_texCoord;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;
uniform vec2 u_resolution;

// Оверлеи
uniform bool u_enablePeaking;
uniform float u_peakingThreshold;
uniform vec4 u_peakingColor;

uniform bool u_enableZebra;
uniform float u_zebraThreshold;

uniform bool u_enableFalseColor;

// Rec.601 luma
float luma(vec3 color) {
    return dot(color, vec3(0.299, 0.587, 0.114));
}

vec3 getFalseColor(float l) {
    // Дискретные зоны экспозиции:
    // < 5%: Фиолетовый (клиппинг в тенях)
    if (l < 0.05) return vec3(0.5, 0.0, 0.5);
    // 5-20%: Синий (глубокие тени)
    if (l < 0.20) return vec3(0.0, 0.0, 1.0);
    // 42-48%: Зеленый (среднесерое, 18% gray)
    if (l > 0.42 && l < 0.48) return vec3(0.0, 1.0, 0.0);
    // 52-58%: Розовый (оттенок кожи)
    if (l > 0.52 && l < 0.58) return vec3(1.0, 0.4, 0.7);
    // 80-95%: Желтый (светлые участки, пред-пересвет)
    if (l > 0.80 && l < 0.95) return vec3(1.0, 1.0, 0.0);
    // > 95%: Красный (клиппинг в светах)
    if (l >= 0.95) return vec3(1.0, 0.0, 0.0);
    
    return vec3(l); // Остальное в ЧБ для контекста
}

void main() {
    vec4 baseColor = texture2D(u_texture, v_texCoord);
    vec3 outColor = baseColor.rgb;
    
    float centerLuma = luma(outColor);
    
    // 1. Ложные цвета (базовый слой)
    if (u_enableFalseColor) {
        outColor = getFalseColor(centerLuma);
    }
    
    // 2. Зебра (поверх ложных цветов, чтобы показать абсолютный пересвет)
    if (u_enableZebra) {
        if (centerLuma > u_zebraThreshold) {
            vec2 fragCoord = v_texCoord * u_resolution;
            float period = 20.0;
            // Полосы под углом 45 градусов
            float stripe = mod(fragCoord.x + fragCoord.y, period);
            if (stripe < period * 0.5) {
                outColor = vec3(0.0); // Черные полосы
            } else {
                outColor = vec3(1.0); // Белые полосы
            }
        }
    }
    
    // 3. Фокус-пикинг (самый верхний слой, так как резкость критична)
    if (u_enablePeaking) {
        float dx = u_texelSize.x;
        float dy = u_texelSize.y;
        
        float g11 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, -dy)).rgb);
        float g12 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, -dy)).rgb);
        float g13 = luma(texture2D(u_texture, v_texCoord + vec2(dx, -dy)).rgb);
        
        float g21 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, 0.0)).rgb);
        // g22 = centerLuma
        float g23 = luma(texture2D(u_texture, v_texCoord + vec2(dx, 0.0)).rgb);
        
        float g31 = luma(texture2D(u_texture, v_texCoord + vec2(-dx, dy)).rgb);
        float g32 = luma(texture2D(u_texture, v_texCoord + vec2(0.0, dy)).rgb);
        float g33 = luma(texture2D(u_texture, v_texCoord + vec2(dx, dy)).rgb);
        
        // Свертка Собеля 3x3
        float gx = (g13 + 2.0 * g23 + g33) - (g11 + 2.0 * g21 + g31);
        float gy = (g31 + 2.0 * g32 + g33) - (g11 + 2.0 * g12 + g13);
        
        // L1 норма, масштабирование до 0-255 для совпадения с numpy
        float magnitude = (abs(gx) + abs(gy)) * 255.0;
        
        if (magnitude > u_peakingThreshold) {
            outColor = mix(outColor, u_peakingColor.rgb, u_peakingColor.a);
        }
    }
    
    gl_FragColor = vec4(outColor, 1.0);
}
"""

from PySide6.QtOpenGL import QOpenGLShader, QOpenGLShaderProgram
from PySide6.QtOpenGLWidgets import QOpenGLWidget
import ctypes

class GLOverlayWidget(QOpenGLWidget, QOpenGLFunctions):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.shader_program = None
        
        self.enable_peaking = True
        self.peaking_threshold = 150.0
        
        self.enable_zebra = False
        self.zebra_threshold = 0.95
        
        self.enable_false_color = False
        
        self.texture_id = None
        self.image_width = 800
        self.image_height = 600
        
        self.vertices = np.array([
            -1.0, -1.0, 0.0, 0.0, 1.0,
             1.0, -1.0, 0.0, 1.0, 1.0,
            -1.0,  1.0, 0.0, 0.0, 0.0,
             1.0,  1.0, 0.0, 1.0, 0.0
        ], dtype=np.float32)

    def initializeGL(self):
        self.initializeOpenGLFunctions()
        
        self.shader_program = QOpenGLShaderProgram()
        self.shader_program.addShaderFromSourceCode(QOpenGLShader.Vertex, VERTEX_SHADER)
        self.shader_program.addShaderFromSourceCode(QOpenGLShader.Fragment, FRAGMENT_SHADER)
        self.shader_program.link()
        
        self.texture_id = self.glGenTextures(1)
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MIN_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_MAG_FILTER, self.GL_LINEAR)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_S, self.GL_CLAMP_TO_EDGE)
        self.glTexParameteri(self.GL_TEXTURE_2D, self.GL_TEXTURE_WRAP_T, self.GL_CLAMP_TO_EDGE)
        
        # Create a test pattern image
        img = np.zeros((self.image_height, self.image_width, 3), dtype=np.uint8)
        
        # Add gradient to test zebra and false color
        gradient = np.tile(np.linspace(0, 255, self.image_width, dtype=np.uint8), (self.image_height, 1))
        img[:, :, 0] = gradient
        img[:, :, 1] = gradient
        img[:, :, 2] = gradient
        
        # Add high contrast edges for focus peaking
        img[200:400, 200:400] = 0
        img[250:350, 250:350] = 255
        img[275:325, 275:325] = 128
        
        self.glTexImage2D(self.GL_TEXTURE_2D, 0, self.GL_RGB, self.image_width, self.image_height, 0, self.GL_RGB, self.GL_UNSIGNED_BYTE, img.tobytes())

    def resizeGL(self, w, h):
        self.glViewport(0, 0, w, h)

    def paintGL(self):
        self.glClearColor(0.0, 0.0, 0.0, 1.0)
        self.glClear(self.GL_COLOR_BUFFER_BIT)
        
        self.shader_program.bind()
        
        self.glBindTexture(self.GL_TEXTURE_2D, self.texture_id)
        
        self.shader_program.setUniformValue("u_texture", 0)
        self.shader_program.setUniformValue("u_texelSize", 1.0 / self.image_width, 1.0 / self.image_height)
        self.shader_program.setUniformValue("u_resolution", float(self.image_width), float(self.image_height))
        
        self.shader_program.setUniformValue("u_enablePeaking", self.enable_peaking)
        self.shader_program.setUniformValue("u_peakingThreshold", self.peaking_threshold)
        self.shader_program.setUniformValue("u_peakingColor", 245.0/255.0, 166.0/255.0, 35.0/255.0, 230.0/255.0)
        
        self.shader_program.setUniformValue("u_enableZebra", self.enable_zebra)
        self.shader_program.setUniformValue("u_zebraThreshold", self.zebra_threshold)
        
        self.shader_program.setUniformValue("u_enableFalseColor", self.enable_false_color)
        
        pos_loc = self.shader_program.attributeLocation("a_position")
        tex_loc = self.shader_program.attributeLocation("a_texCoord")
        
        self.shader_program.enableAttributeArray(pos_loc)
        self.shader_program.enableAttributeArray(tex_loc)
        
        # In PySide6, we can use setAttributeArray with numpy array data directly but need to specify tuple/format correctly
        # We can also just use VBOs or pointer to bytes.
        
        stride = 5 * 4 # 5 floats * 4 bytes
        self.shader_program.setAttributeArray(pos_loc, self.vertices.ctypes.data, self.GL_FLOAT, 0, 3, stride)
        self.shader_program.setAttributeArray(tex_loc, self.vertices.ctypes.data + 3*4, self.GL_FLOAT, 0, 2, stride)
        
        self.glDrawArrays(self.GL_TRIANGLE_STRIP, 0, 4)
        
        self.shader_program.disableAttributeArray(pos_loc)
        self.shader_program.disableAttributeArray(tex_loc)
        self.shader_program.release()

class DemoWindow(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("GL Overlays Demo")
        self.resize(800, 700)
        
        layout = QVBoxLayout(self)
        
        self.gl_widget = GLOverlayWidget()
        self.gl_widget.setMinimumSize(800, 600)
        layout.addWidget(self.gl_widget)
        
        controls = QHBoxLayout()
        
        self.cb_peaking = QCheckBox("Focus Peaking")
        self.cb_peaking.setChecked(True)
        self.cb_peaking.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_peaking)
        
        self.cb_zebra = QCheckBox("Zebra")
        self.cb_zebra.setChecked(False)
        self.cb_zebra.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_zebra)
        
        self.cb_false_color = QCheckBox("False Color")
        self.cb_false_color.setChecked(False)
        self.cb_false_color.stateChanged.connect(self.update_gl)
        controls.addWidget(self.cb_false_color)
        
        layout.addLayout(controls)
        
    def update_gl(self):
        self.gl_widget.enable_peaking = self.cb_peaking.isChecked()
        self.gl_widget.enable_zebra = self.cb_zebra.isChecked()
        self.gl_widget.enable_false_color = self.cb_false_color.isChecked()
        self.gl_widget.update()

if __name__ == "__main__":
    # Ensure OpenGL ES 2.0 context is requested for testing parity
    fmt = QSurfaceFormat()
    fmt.setRenderableType(QSurfaceFormat.OpenGLES)
    fmt.setVersion(2, 0)
    QSurfaceFormat.setDefaultFormat(fmt)
    
    app = QApplication(sys.argv)
    win = DemoWindow()
    win.show()
    sys.exit(app.exec())
