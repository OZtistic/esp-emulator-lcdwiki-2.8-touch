#include <QApplication>
#include <QMetaType>

#include "FrameStore.hpp"
#include "MainWindow.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("OZtistic"));
    QApplication::setApplicationName(QStringLiteral("es3c28p-gui"));
    qRegisterMetaType<FrameUpdate>("FrameUpdate");

    MainWindow window;
    window.show();
    return app.exec();
}
