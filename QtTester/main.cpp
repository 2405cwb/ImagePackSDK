#include <QApplication>
#include "ImagePackTesterWindow.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    ImagePackTesterWindow window;
    window.show();
    return app.exec();
}
