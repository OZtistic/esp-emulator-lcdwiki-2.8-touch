#include <QApplication>

#include "MainWindow.hpp"
#include "Theme.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("OZtistic"));
    QApplication::setApplicationName(QStringLiteral("es3c28p-card-manager"));
    app.setStyleSheet(Theme::styleSheet());

    MainWindow window;
    window.show();
    return app.exec();
}
