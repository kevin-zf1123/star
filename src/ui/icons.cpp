#include "icons.hpp"
#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <vector>

namespace paintman {
namespace {
// One drawing element on the 24x24 design grid. The first character selects
// the paint mode: 's' solid stroke, 'd' dashed stroke, 'f' fill. The rest is a
// path program with absolute coordinates:
//   M x y | L x y | H x | V y | Q cx cy x y | C c1x c1y c2x c2y x y | Z
//   R x y w h radius (rounded rectangle) | E cx cy rx ry (ellipse)
using Program = std::vector<const char *>;

const QHash<QString, Program> &programs() {
    static const QHash<QString, Program> table{
        // --- tools ---------------------------------------------------------
        {"tool-SLRC", {"d R 4 5.5 16 13 0.5"}},
        {"tool-SLLA", {"s M 7.5 14.5 C 2 12.5 3 5 12 5 C 21 5 22 13 13 14.5 C 10 15 7.5 16 8 18 C 8.3 19.6 10.2 20 11.2 19"}},
        {"tool-SLWD", {"s M 4 20 L 13.5 10.5", "s M 17 3 V 8 M 14.5 5.5 H 19.5 M 20 11 V 14 M 18.5 12.5 H 21.5 M 9.5 3.5 V 6.5 M 8 5 H 11"}},
        {"tool-SLTR", {"d M 5 15 C 5 11 9 12 11 9 C 13 6 18 5 19 8 C 20 11 16 12 14 15 C 12 18 5 19 5 15 Z", "f E 12 12 1.5 1.5"}},
        {"tool-SLOB", {"s M 6.5 3.5 V 18 L 10.3 14.6 L 13 20.5 L 15.2 19.5 L 12.5 13.7 L 17.5 13.5 Z"}},
        {"tool-HAND", {"s M 8 12.5 V 6 Q 8 4.6 9.25 4.6 Q 10.5 4.6 10.5 6 V 11 M 10.5 6 V 4.4 Q 10.5 3 11.75 3 Q 13 3 13 4.4 V 11 M 13 5.4 Q 13 4 14.25 4 Q 15.5 4 15.5 5.4 V 11.5 M 15.5 7.4 Q 15.5 6 16.75 6 Q 18 6 18 7.4 V 14 Q 18 21 12.5 21 Q 9 21 7.5 18.5 L 4.8 14 Q 4 12.6 5.2 12 Q 6.3 11.5 7.2 12.8 L 8 14"}},
        {"tool-SPUI", {"s M 13.5 8.5 L 5.5 16.5 L 4.5 19.5 L 7.5 18.5 L 15.5 10.5", "s M 12 7 L 17 12", "f E 17.6 6.4 2.8 2.8"}},
        {"tool-LYMV", {"s M 12 3 V 21 M 3 12 H 21 M 9 6 L 12 3 L 15 6 M 9 18 L 12 21 L 15 18 M 6 9 L 3 12 L 6 15 M 18 9 L 21 12 L 18 15"}},
        {"tool-LTMV", {"s R 3 3 18 18 2.5", "s M 12 7.5 V 16.5 M 7.5 12 H 16.5 M 10.4 9.1 L 12 7.5 L 13.6 9.1 M 10.4 14.9 L 12 16.5 L 13.6 14.9 M 9.1 10.4 L 7.5 12 L 9.1 13.6 M 14.9 10.4 L 16.5 12 L 14.9 13.6"}},
        {"tool-TEXT", {"s M 5 7.5 V 5 H 19 V 7.5 M 12 5 V 19 M 9 19 H 15"}},
        {"tool-PEN ", {"s M 3 21 L 6 11 L 13 5 L 19 11 L 13 18 Z M 3 21 L 10 14 M 13 5 L 16 2 L 22 8 L 19 11", "f E 9 12 3 3"}},
        {"tool-LPUS", {"s M 2 17 Q 10 2 21 15", "s M 12 13 L 12 21 M 9 16 L 12 13 L 15 16"}},
        {"tool-LSMT", {"s M 2 18 Q 8 2 13 12 Q 18 21 22 6"}},
        {"tool-PNCL", {"s M 4 20 L 5 15.5 L 15.5 5 Q 17 3.5 18.5 5 L 19 5.5 Q 20.5 7 19 8.5 L 8.5 19 Z M 14 6.5 L 17.5 10"}},
        {"tool-BRSH", {"s M 20.5 3.5 Q 19 3 17.5 4.5 L 10 12 L 12 14 L 19.5 6.5 Q 21 5 20.5 3.5 Z", "f M 9 13.5 Q 6 13.5 5.5 16.5 Q 5.2 18.8 3.5 19.5 Q 7 21 9.5 19 Q 11.5 17.3 10.5 15 Z"}},
        {"tool-ABRS", {"s R 4 10.5 8 10 1.5", "s M 6.5 10.5 V 7.5 H 9.5 V 10.5", "f E 14 7 1 1", "f E 17 5 1 1", "f E 17 9 1 1", "f E 20 3.5 1 1", "f E 20 7 1 1", "f E 20 10.5 1 1"}},
        {"tool-ERAS", {"s M 9 20 L 4.5 15.5 Q 3.5 14.5 4.5 13.5 L 13.5 4.5 Q 14.5 3.5 15.5 4.5 L 20 9 Q 21 10 20 11 L 11 20 Z M 8 10 L 14.5 16.5 M 11 20 H 20"}},
        {"tool-BKT ", {"s M 10.5 3.5 L 18.5 11.5 L 11.5 18.5 Q 10 20 8.5 18.5 L 4 14 Q 2.5 12.5 4 11 L 11 4 M 4.2 12.5 H 17.5", "f M 20 14.5 Q 22.2 17.6 22.2 19 Q 22.2 21 20 21 Q 17.8 21 17.8 19 Q 17.8 17.6 20 14.5 Z"}},
        {"tool-CLFL", {"s M 5 8 Q 12 2 19 8 Q 22 14 17 19 Q 10 22 5 17 Q 2 12 5 8 Z", "f E 12 12.3 4.6 4.6"}},
        {"tool-SPFL", {"s M 3.5 17.5 C 8 9 13 16 20 7 M 15.3 6.4 L 20 7 L 19.4 11.7", "f E 6 8 2.4 2.4", "f E 17.5 17.5 2.4 2.4"}},
        {"tool-JINT", {"s M 3 17 Q 6 9 10 12", "s M 14 12 Q 18 15 21 7", "d M 10 12 L 14 12", "f E 10 12 1.7 1.7", "f E 14 12 1.7 1.7"}},
        {"tool-LVOL", {"f R 4 5 16 1.3 0.6", "f R 4 10 16 2.8 1.4", "f R 4 16 16 4.2 2.1"}},
        {"tool-LCOL", {"s M 3 15 C 8 5 12 19 20 8", "f M 18 13.5 Q 20.6 17.2 20.6 18.6 Q 20.6 21 18 21 Q 15.4 21 15.4 18.6 Q 15.4 17.2 18 13.5 Z"}},
        {"tool-DUST", {"f E 7 8 1.3 1.3", "f E 13 6 1 1", "f E 16.5 12.5 1.4 1.4", "f E 8.5 15.5 1 1", "f E 17 18.5 1.1 1.1", "s M 4 20 L 20 4"}},
        {"tool-ABEF", {"s M 5 17 C 8 7 16 17 19 7", "s E 5 17 2 2", "s E 19 7 2 2", "d M 5 21 C 9 11 15 21 19 11"}},
        {"tool-FRMV", {"s M 3 8 V 4 H 8 M 16 4 H 21 V 8 M 21 16 V 20 H 16 M 8 20 H 3 V 16", "s M 7 12 H 17 M 12 7 V 17 M 7 12 L 9 10 M 7 12 L 9 14 M 17 12 L 15 10 M 17 12 L 15 14"}},
        {"tool-VPMV", {"s M 3 20 L 12 7 L 21 20 M 3 14 L 12 7 L 21 14 M 12 7 V 21", "s E 12 5 2 2"}},
        {"tool-TRNS", {"s M 5 6 L 18 4 L 20 18 L 7 20 Z", "s R 3 4 4 4 0", "s R 16 2 4 4 0", "s R 18 16 4 4 0", "s R 5 18 4 4 0"}},
        {"tool-BLUR", {"s M 12 3.5 Q 18.5 11 18.5 14.5 Q 18.5 20.5 12 20.5 Q 5.5 20.5 5.5 14.5 Q 5.5 11 12 3.5 Z"}},
        {"tool-LINE", {"s M 5 19 L 19 5", "f E 5 19 1.8 1.8", "f E 19 5 1.8 1.8"}},
        {"tool-CURV", {"s M 4.5 19 C 6 6 16 18 19.5 5", "f E 4.5 19 1.8 1.8", "f E 19.5 5 1.8 1.8"}},
        {"tool-PLLN", {"s M 4 18 L 9 7 L 14.5 15 L 20 6", "f E 4 18 1.7 1.7", "f E 9 7 1.7 1.7", "f E 14.5 15 1.7 1.7", "f E 20 6 1.7 1.7"}},
        {"tool-BFIL", {"s R 3 4 12 16 1", "s M 6 8 H 11 M 6 12 H 11 M 6 16 H 11 M 17 10 L 21 13 L 17 16 M 14 13 H 21"}},
        {"tool-GRAD", {"s R 3.5 5 17 14 2", "f R 6 7.5 3.2 9 0", "f R 10.5 7.5 2.2 9 0", "f R 14 7.5 1.3 9 0", "f R 16.8 7.5 0.7 9 0"}},
        {"tool-STMP", {"s M 9 4 H 15 Q 16 4 15.7 5.2 L 14.5 11 H 9.5 L 8.3 5.2 Q 8 4 9 4 Z", "s R 5 11 14 5 1.5", "s M 5 20 H 19"}},
        {"tool-SHAP", {"s R 3.5 9.5 11 11 1.5", "s E 15.5 8.5 5.5 5.5"}},
        {"tool-ZOOM", {"s E 10.5 10.5 6.5 6.5", "s M 15.3 15.3 L 20.5 20.5"}},
        // --- commands ------------------------------------------------------
        {"new", {"s M 13.5 3 H 7 Q 5.5 3 5.5 4.5 V 19.5 Q 5.5 21 7 21 H 17 Q 18.5 21 18.5 19.5 V 8 Z M 13.5 3 V 8 H 18.5 M 12 11.5 V 17.5 M 9 14.5 H 15"}},
        {"open", {"s M 3.5 18 V 6 Q 3.5 4.5 5 4.5 H 9 L 11 7 H 19 Q 20.5 7 20.5 8.5 V 18 Q 20.5 19.5 19 19.5 H 5 Q 3.5 19.5 3.5 18 Z"}},
        {"open-sequence", {"s M 3.5 18 V 6 Q 3.5 4.5 5 4.5 H 9 L 11 7 H 19 Q 20.5 7 20.5 8.5 V 18 Q 20.5 19.5 19 19.5 H 5 Q 3.5 19.5 3.5 18 Z", "s M 7.5 11.5 H 16.5 M 7.5 15.2 H 16.5"}},
        {"save", {"s M 5 3.5 H 16 L 20.5 8 V 19 Q 20.5 20.5 19 20.5 H 5 Q 3.5 20.5 3.5 19 V 5 Q 3.5 3.5 5 3.5 Z M 8 3.5 V 8.5 H 15 V 3.5 M 7.5 20.5 V 14 H 16.5 V 20.5"}},
        {"save-all", {"s M 7 6.5 H 16.5 L 20.5 10.5 V 19 Q 20.5 20.5 19 20.5 H 8.5 Q 7 20.5 7 19 Z M 10.5 20.5 V 15.5 H 17 V 20.5", "s M 3.5 16.5 V 5 Q 3.5 3.5 5 3.5 H 14"}},
        {"undo", {"s M 8.5 5 L 4 9.5 L 8.5 14 M 4 9.5 H 14 Q 20 9.5 20 14.5 Q 20 19.5 14 19.5 H 11"}},
        {"redo", {"s M 15.5 5 L 20 9.5 L 15.5 14 M 20 9.5 H 10 Q 4 9.5 4 14.5 Q 4 19.5 10 19.5 H 13"}},
        {"first", {"s M 6 5.5 V 18.5", "f M 18 5.5 L 9.5 12 L 18 18.5 Z", "s M 18 5.5 L 9.5 12 L 18 18.5 Z"}},
        {"previous", {"f M 16 5.5 L 7.5 12 L 16 18.5 Z", "s M 16 5.5 L 7.5 12 L 16 18.5 Z"}},
        {"next", {"f M 8 5.5 L 16.5 12 L 8 18.5 Z", "s M 8 5.5 L 16.5 12 L 8 18.5 Z"}},
        {"last", {"s M 18 5.5 V 18.5", "f M 6 5.5 L 14.5 12 L 6 18.5 Z", "s M 6 5.5 L 14.5 12 L 6 18.5 Z"}},
        {"play", {"s M 7 4.5 L 19 12 L 7 19.5 Z"}},
        {"zoom-in", {"s E 10.5 10.5 6.5 6.5", "s M 15.3 15.3 L 20.5 20.5 M 10.5 7.5 V 13.5 M 7.5 10.5 H 13.5"}},
        {"zoom-out", {"s E 10.5 10.5 6.5 6.5", "s M 15.3 15.3 L 20.5 20.5 M 7.5 10.5 H 13.5"}},
        {"fit", {"s M 4 9 V 4 H 9 M 15 4 H 20 V 9 M 20 15 V 20 H 15 M 9 20 H 4 V 15", "s R 8.5 8.5 7 7 1"}},
        {"actual", {"s M 5 9 L 7.5 7.5 V 16.5 M 16 9 L 18.5 7.5 V 16.5", "f E 12 10 1.1 1.1", "f E 12 14.5 1.1 1.1"}},
        {"grid", {"s R 3.5 3.5 17 17 1.5", "s M 9.2 3.5 V 20.5 M 14.8 3.5 V 20.5 M 3.5 9.2 H 20.5 M 3.5 14.8 H 20.5"}},
        {"guide", {"s M 8 3 V 21 M 3 9 H 21", "d R 11.5 12.5 8 7 1"}},
        {"ruler", {"s R 3 8 18 8 1.5", "s M 7 8 V 11.5 M 11 8 V 13 M 15 8 V 11.5 M 18.5 8 V 11"}},
        {"transparent", {"s R 3.5 3.5 17 17 1.5", "f R 3.5 3.5 8.5 8.5 0", "f R 12 12 8.5 8.5 0"}},
        {"color-check", {"s E 12 12 8.5 8.5", "s M 8 12.3 L 11 15.2 L 16.2 9.2"}},
        {"light-table", {"s M 9 17 H 15 M 10 20 H 14 M 8.5 14 Q 5.5 11.5 5.5 9 Q 5.5 3.5 12 3.5 Q 18.5 3.5 18.5 9 Q 18.5 11.5 15.5 14 Z"}},
        {"panels", {"s R 3.5 4.5 17 15 2", "s M 8.5 4.5 V 19.5 M 15.5 4.5 V 19.5"}},
        {"layers", {"s M 12 3.5 L 21 8.5 L 12 13.5 L 3 8.5 Z M 3.5 12.5 L 12 17.2 L 20.5 12.5 M 3.5 16 L 12 20.7 L 20.5 16"}},
        {"palette", {"s M 12 3.5 Q 20.5 3.5 20.5 10.5 Q 20.5 14.5 16.5 14.5 H 14.5 Q 13 14.5 13 16 Q 13 16.8 13.6 17.6 Q 14.5 19 13.5 20 Q 13 20.5 12 20.5 Q 3.5 20.5 3.5 12 Q 3.5 3.5 12 3.5 Z", "f E 8 10.5 1.3 1.3", "f E 12 7.5 1.3 1.3", "f E 16 9.5 1.3 1.3"}},
        {"chart", {"f R 4 4 6.5 6.5 1", "s R 13.5 4 6.5 6.5 1", "s R 4 13.5 6.5 6.5 1", "f R 13.5 13.5 6.5 6.5 1"}},
        {"browser", {"s R 3.5 4 17 16 2", "s M 7.5 4 V 20 M 16.5 4 V 20 M 3.5 9.3 H 7.5 M 3.5 14.7 H 7.5 M 16.5 9.3 H 20.5 M 16.5 14.7 H 20.5"}},
        {"previewer", {"s R 3 5 18 14 2", "f M 10 9 L 15 12 L 10 15 Z"}},
        {"batch", {"s M 4 6 H 13.5 M 4 12 H 13.5 M 4 18 H 13.5 M 17 4 L 20 6 L 17 8 M 17 10 L 20 12 L 17 14 M 17 16 L 20 18 L 17 20"}},
        {"locator", {"s E 12 12 6.5 6.5", "s M 12 2.5 V 7 M 12 17 V 21.5 M 2.5 12 H 7 M 17 12 H 21.5"}},
        {"reference", {"s R 3.5 4.5 17 15 2", "s M 3.5 16 L 8.5 11 L 12.5 15 L 15.5 12.5 L 20.5 17", "f E 15.5 8.5 1.4 1.4"}},
        {"options", {"s M 4 7 H 10.5 M 15.5 7 H 20 M 4 17 H 7.5 M 12.5 17 H 20", "s E 13 7 2.3 2.3", "s E 10 17 2.3 2.3"}},
        {"tools", {"s R 4 4 6.5 6.5 1.5", "s R 13.5 4 6.5 6.5 1.5", "s R 4 13.5 6.5 6.5 1.5", "s R 13.5 13.5 6.5 6.5 1.5"}},
        {"menu", {"s M 5 7 H 19 M 5 12 H 19 M 5 17 H 19"}},
    };
    return table;
}

QPainterPath parse(const char *program) {
    QPainterPath path;
    const auto tokens = QString::fromLatin1(program).split(' ', Qt::SkipEmptyParts);
    qsizetype i = 0;
    const auto number = [&] { return i < tokens.size() ? tokens[i++].toDouble() : 0.0; };
    while (i < tokens.size()) {
        const auto command = tokens[i++];
        const char op = command.size() == 1 ? command[0].toLatin1() : '\0';
        if (op == 'M') {
            const auto x = number(), y = number();
            path.moveTo(x, y);
        } else if (op == 'L') {
            const auto x = number(), y = number();
            path.lineTo(x, y);
        } else if (op == 'H')
            path.lineTo(number(), path.currentPosition().y());
        else if (op == 'V')
            path.lineTo(path.currentPosition().x(), number());
        else if (op == 'Q') {
            const auto cx = number(), cy = number(), x = number(), y = number();
            path.quadTo(cx, cy, x, y);
        } else if (op == 'C') {
            const auto ax = number(), ay = number(), bx = number(), by = number(), x = number(), y = number();
            path.cubicTo(ax, ay, bx, by, x, y);
        } else if (op == 'Z')
            path.closeSubpath();
        else if (op == 'R') {
            const auto x = number(), y = number(), w = number(), h = number(), r = number();
            path.addRoundedRect(QRectF(x, y, w, h), r, r);
        } else if (op == 'E') {
            const auto cx = number(), cy = number(), rx = number(), ry = number();
            path.addEllipse(QPointF(cx, cy), rx, ry);
        }
    }
    return path;
}

struct Element {
    char mode;
    QPainterPath path;
};

class PathIconEngine final : public QIconEngine {
    std::vector<Element> elements_;

  public:
    explicit PathIconEngine(const Program &program) {
        for (const auto *item : program)
            elements_.push_back({item[0], parse(item + 2)});
    }
    explicit PathIconEngine(std::vector<Element> elements) : elements_(std::move(elements)) {}
    QIconEngine *clone() const override { return new PathIconEngine(elements_); }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        const auto palette = QApplication::palette();
        QColor color = palette.color(QPalette::Active, QPalette::ButtonText);
        if (mode == QIcon::Disabled)
            color = palette.color(QPalette::Disabled, QPalette::ButtonText);
        else if (state == QIcon::On || mode == QIcon::Selected)
            color = palette.color(QPalette::Active, QPalette::HighlightedText);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const auto side = qMin(rect.width(), rect.height());
        painter->translate(rect.x() + (rect.width() - side) / 2.0, rect.y() + (rect.height() - side) / 2.0);
        painter->scale(side / 24.0, side / 24.0);
        // Keep hairlines readable in 16 px slots without bloating 24 px ones.
        const double width = side <= 18 ? 1.9 : 1.6;
        QPen solid(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        QPen dashed(solid);
        dashed.setDashPattern({1.7, 1.7});
        dashed.setCapStyle(Qt::FlatCap);
        for (const auto &element : elements_) {
            if (element.mode == 'f') {
                painter->setPen(Qt::NoPen);
                painter->setBrush(color);
            } else {
                painter->setPen(element.mode == 'd' ? dashed : solid);
                painter->setBrush(Qt::NoBrush);
            }
            painter->drawPath(element.path);
        }
        painter->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap pixmap(size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }
};
} // namespace

QIcon themed_icon(const QString &name) {
    const auto found = programs().constFind(name);
    return found == programs().constEnd() ? QIcon() : QIcon(new PathIconEngine(*found));
}
QIcon tool_icon(const QString &mnemonic) { return themed_icon("tool-" + mnemonic); }
QIcon panel_icon(const QString &panel) {
    static const QHash<QString, QString> names{
        {"WINDOW_TOOL", "tools"},           {"WINDOW_TOOLOPTION", "options"},   {"WINDOW_LAYER", "layers"},
        {"WINDOW_COLORPALETTE", "palette"}, {"WINDOW_SUBPALETTE", "reference"}, {"WINDOW_LIGHTTABLE", "light-table"},
        {"WINDOW_BROWSER", "browser"},      {"WINDOW_PREVIEWER", "previewer"},  {"WINDOW_BATCH", "batch"},
        {"WINDOW_COLORLOCATOR", "locator"},
    };
    if (panel.startsWith("WINDOW_COLORCHART_"))
        return themed_icon("chart");
    return themed_icon(names.value(panel));
}
QStringList themed_icon_names() {
    auto names = programs().keys();
    names.sort();
    return names;
}
} // namespace paintman
