// Проверка всей цепочки: Qt -> eglfs -> KMS/DRM -> Adreno -> панель.
// Рисует цветные полосы и печатает, каким устройством выполнена отрисовка.
#include <QGuiApplication>
#include <QOpenGLWindow>
#include <QOpenGLFunctions>
#include <QTimer>
#include <QDebug>

class W : public QOpenGLWindow, protected QOpenGLFunctions {
    int frame = 0;
    void initializeGL() override {
        initializeOpenGLFunctions();
        qInfo() << "GL_VENDOR  :" << (const char*)glGetString(GL_VENDOR);
        qInfo() << "GL_RENDERER:" << (const char*)glGetString(GL_RENDERER);
        qInfo() << "GL_VERSION :" << (const char*)glGetString(GL_VERSION);
    }
    void paintGL() override {
        // три полосы, меняющие яркость — видно, что кадры реально идут
        float t = (frame % 60) / 60.0f;
        int h = height() / 3, w = width();
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0,      w, h);   glClearColor(t,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
        glScissor(0, h,      w, h);   glClearColor(0,t,0,1); glClear(GL_COLOR_BUFFER_BIT);
        glScissor(0, 2*h,    w, h);   glClearColor(0,0,t,1); glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        if (++frame % 60 == 0) qInfo() << "кадров отрисовано:" << frame;
        update();
    }
};

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    W w; w.showFullScreen();
    QTimer::singleShot(20000, &app, &QGuiApplication::quit);
    return app.exec();
}
