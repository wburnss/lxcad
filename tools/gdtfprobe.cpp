// Prints what rigplan reads from .gdtf files, to check the parser by hand.
#include <QCoreApplication>
#include <QTextStream>
#include "gdtf.h"
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    for (const QString &path : app.arguments().mid(1)) {
        QString error;
        const GdtfType t = Gdtf::load(path, &error);
        if (!t.isValid()) { out << "ERROR " << path << ": " << error << "\n"; continue; }
        out << t.label() << " | moving=" << t.moving << " beam=" << t.beamAngle << " w=" << t.weight
            << "kg p=" << t.power << "W parts=" << t.outline.size() << " emitters=" << t.emitters.size()
            << " bounds=" << t.bounds().width() << "x" << t.bounds().height() << " thumb=" << t.thumbnailFormat << "\n   ";
        for (const auto &m : t.modes) out << m.name << ":" << m.footprint << "  ";
        out << "\n";
    }
}
