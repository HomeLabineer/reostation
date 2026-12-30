// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Theme.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QRegularExpression>
#include <QStyleFactory>
#include <QStyleHints>
#include <QTextDocument>
#include <QWidget>

namespace theme {

static const Colours kLight{QColor(0xf3f4f7), QColor(0xffffff), QColor(0xeef0f4), QColor(0xe4e7ee), QColor(0xd9dde5), QColor(0x191c22),
                            QColor(0x596273), QColor(0xf2a83b), QColor(0x231500), QColor(0x945600), QColor(0x14161b), QColor(0x2c8a55), QColor(0xc23b32), false};
static const Colours kDark{QColor(0x0f1115), QColor(0x171a20), QColor(0x21252d), QColor(0x2b303a), QColor(0x2a2f39), QColor(0xe9ebf0),
                           QColor(0x9ba4b4), QColor(0xf2a83b), QColor(0x231500), QColor(0xf6b95c), QColor(0x08090b), QColor(0x55b981), QColor(0xf0776d), true};

static Mode s_mode = Mode::System;
static Colours s_now = kLight;

const Colours &now() { return s_now; }
Mode mode() { return s_mode; }
QString name(Mode m) { return m == Mode::Light ? QStringLiteral("light") : m == Mode::Dark ? QStringLiteral("dark") : QStringLiteral("system"); }
Mode fromName(const QString &s) { return s == u"light" ? Mode::Light : s == u"dark" ? Mode::Dark : Mode::System; }

static QString sheet(const Colours &c)
{
    QString s = QStringLiteral(R"(
QWidget { color: @text; }
QMainWindow, QDialog, #page, QMessageBox { background: @window; }
QWidget[side="left"], QWidget[side="right"] { background: @surface; border: none; }
QWidget[side="left"] { border-right: 1px solid @border; }
QWidget[side="right"] { border-left: 1px solid @border; }
#card { background: @surface; border: 1px solid @border; border-radius: 12px; }
#cardButton { background: @raised; border: 1px solid transparent; border-radius: 12px; text-align: left; }
#cardButton:hover { background: @hover; }
#cardButton:focus, #cardButton:checked { border-color: @accent; }
#heading { font-size: 15pt; font-weight: 600; }
#title { font-weight: 600; }
#tip { background: @raised; border-radius: 10px; }
#stepNumber { background: @accent; color: @onAccent; border-radius: 12px; font-weight: 600; }
#key { background: @raised; border: 1px solid @border; border-radius: 5px; padding: 1px 7px; font-weight: 600; }
#big { font-size: 20pt; font-weight: 600; }
#muted, #section, #followText { color: @muted; }
#section { font-size: 8.5pt; font-weight: 600; }

QPushButton, QToolButton { background: transparent; border: 1px solid transparent; border-radius: 8px; padding: 6px 10px; }
QPushButton { background: @raised; }
QPushButton:hover, QToolButton:hover { background: @hover; }
QPushButton:pressed, QToolButton:pressed { background: @border; }
QPushButton:focus, QToolButton:focus { border-color: @accent; }
QPushButton:disabled, QToolButton:disabled { color: @faint; }
QToolButton:checked { background: @hover; color: @accentText; }
QToolButton::menu-indicator, QPushButton::menu-indicator { image: none; width: 0; }
QPushButton[primary="true"], QToolButton[primary="true"] { background: @accent; color: @onAccent; font-weight: 600; padding: 7px 14px; }
QPushButton[primary="true"]:hover, QToolButton[primary="true"]:hover { background: @accentHover; }
QPushButton[primary="true"]:focus, QToolButton[primary="true"]:focus { border-color: @text; }
QPushButton[primary="true"]:disabled, QToolButton[primary="true"]:disabled { background: @raised; color: @faint; }
QToolButton[popupMode="1"] { padding-right: 24px; }
QToolButton::menu-button { border: none; border-top-right-radius: 8px; border-bottom-right-radius: 8px; width: 20px; }
QToolButton::menu-button:hover { background: @border; }
QToolButton::menu-arrow { image: url(@arrow); width: 11px; height: 11px; }
QToolButton[tight="true"] { padding: 6px 4px; }
QToolButton[round="true"] { background: @accent; border-radius: 19px; padding: 0; min-width: 36px; min-height: 36px; }
QToolButton[round="true"]:hover { background: @accentHover; }
QToolButton[round="true"]:focus { border-color: @text; }
QPushButton[nav="true"] { background: transparent; text-align: left; padding: 9px 12px; }
QPushButton[nav="true"]:hover { background: @raised; }
QPushButton[nav="true"]:checked { background: @hover; font-weight: 600; }
QPushButton[camera="true"] { background: transparent; text-align: left; padding: 8px 10px; }
QPushButton[camera="true"]:hover { background: @raised; }
QPushButton[camera="true"]:checked { background: @hover; font-weight: 600; }
QPushButton[camera="true"]:disabled { color: @faint; }
#segment { background: @raised; border-radius: 9px; }
#segment QToolButton { padding: 5px 12px; margin: 2px; color: @muted; }
#segment QToolButton:checked { background: @segment; color: @text; border-color: @border; }
#segment QToolButton:focus { border-color: @accent; }
QToolButton[chip="true"] { background: transparent; border-color: @border; color: @muted; padding: 5px 9px; }
QToolButton[chip="true"][popupMode="1"] { padding-right: 26px; }
QToolButton[chip="true"]:checked { background: @chip; color: @text; border-color: @muted; }
QToolButton[chip="true"]:focus { border-color: @accent; }

QLineEdit, QPlainTextEdit, QAbstractSpinBox, QComboBox { background: @field; border: 1px solid @border; border-radius: 8px; padding: 6px 9px; selection-background-color: @accent; selection-color: @onAccent; }
QLineEdit:focus, QPlainTextEdit:focus, QAbstractSpinBox:focus, QComboBox:focus { border-color: @accent; }
QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled { color: @faint; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox::down-arrow { image: url(@arrow); width: 12px; height: 12px; }
QComboBox QAbstractItemView, QMenu { background: @surface; border: 1px solid @border; padding: 4px; selection-background-color: @hover; selection-color: @text; }
QMenu::item { padding: 7px 22px 7px 12px; border-radius: 6px; }
QMenu::item:selected { background: @hover; }
QMenu::item:disabled { color: @faint; }
QMenu::separator { height: 1px; background: @border; margin: 4px 8px; }

QListWidget { background: transparent; border: none; }
QListWidget::item { padding: 7px 8px; border-radius: 8px; }
QListWidget::item:hover { background: @raised; }
QListWidget::item:selected { background: @hover; color: @text; }
QListWidget::item:disabled { color: @faint; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid @muted; border-radius: 4px; background: @field; }
QCheckBox::indicator:checked { border-color: @accent; background: @accent; image: url(:/packaging/check.png); }
QCheckBox::indicator:focus { border-color: @accent; }
QCheckBox::indicator:disabled { border-color: @border; }
QScrollArea, #scrollBody { background: transparent; border: none; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: @border; border-radius: 4px; min-height: 30px; margin: 1px; }
QScrollBar::handle:vertical:hover { background: @muted; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: @border; border-radius: 4px; min-width: 30px; margin: 1px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QProgressBar { background: @raised; border: none; border-radius: 3px; min-height: 6px; max-height: 6px; }
QProgressBar::chunk { background: @accent; border-radius: 3px; }
QToolTip { background: @text; color: @surface; border: none; padding: 4px 7px; }
QPushButton[handle="left"], QPushButton[handle="right"] { background: @accent; color: #231500; border: 1px solid #231500; border-radius: 0px; font-weight: 800; padding: 0px; font-size: 15px; }
QPushButton[handle="left"] { border-left: none; border-top-right-radius: 7px; border-bottom-right-radius: 7px; }
QPushButton[handle="right"] { border-right: none; border-top-left-radius: 7px; border-bottom-left-radius: 7px; }
QPushButton[handle="left"]:hover, QPushButton[handle="right"]:hover { background: #ffc266; }
QPushButton[handle="left"]:focus, QPushButton[handle="right"]:focus { background: #231500; color: @accent; border-color: @accent; }
#toast { background: @text; border-radius: 10px; }
#toast QLabel { color: @surface; }
#toast QPushButton { background: transparent; color: @toastLink; font-weight: 600; }

QCalendarWidget QWidget#qt_calendar_navigationbar { background: transparent; }
QCalendarWidget QToolButton { padding: 4px 8px; font-weight: 600; }
QCalendarWidget QAbstractItemView { background: @surface; border: none; outline: 0; selection-background-color: @accent; selection-color: @onAccent; }
)");
    const auto mix = [](const QColor &a, const QColor &b, double t) {
        return QColor::fromRgbF(float(a.redF() * (1 - t) + b.redF() * t), float(a.greenF() * (1 - t) + b.greenF() * t), float(a.blueF() * (1 - t) + b.blueF() * t));
    };
    const QHash<QString, QColor> map{
        {QStringLiteral("text"), c.text}, {QStringLiteral("window"), c.window}, {QStringLiteral("surface"), c.surface}, {QStringLiteral("raised"), c.raised},
        {QStringLiteral("hover"), c.hover}, {QStringLiteral("border"), c.border}, {QStringLiteral("muted"), c.muted}, {QStringLiteral("accent"), c.accent},
        {QStringLiteral("onAccent"), c.onAccent}, {QStringLiteral("accentText"), c.accentText}, {QStringLiteral("accentHover"), c.accent.lighter(110)},
        {QStringLiteral("faint"), mix(c.muted, c.surface, 0.45)}, {QStringLiteral("segment"), c.dark ? c.border.lighter(125) : c.surface},
        {QStringLiteral("chip"), c.dark ? c.hover : c.surface}, {QStringLiteral("field"), c.dark ? c.window : c.surface}, {QStringLiteral("toastLink"), c.dark ? kLight.accentText : kDark.accentText}};
    static const QRegularExpression token(QStringLiteral("@([a-zA-Z]+)"));
    QString out;
    qsizetype at = 0;
    for (auto it = token.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        out += QStringView(s).sliced(at, m.capturedStart() - at);
        out += m.captured(1) == u"arrow" ? QStringLiteral(":/packaging/arrow-%1.png").arg(c.dark ? QStringLiteral("dark") : QStringLiteral("light")) : map.value(m.captured(1)).name();
        at = m.capturedEnd();
    }
    return out + s.sliced(at);
}

static QPalette palette(const Colours &c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.surface);
    p.setColor(QPalette::AlternateBase, c.raised);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::PlaceholderText, c.muted);
    p.setColor(QPalette::Button, c.raised);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, c.onAccent);
    p.setColor(QPalette::ToolTipBase, c.text);
    p.setColor(QPalette::ToolTipText, c.surface);
    p.setColor(QPalette::Link, c.accentText);
    p.setColor(QPalette::Mid, c.border);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, c.muted);
    return p;
}

void setNight(QWidget *w, bool on)
{
    if (w->property("night").toBool() == on)
        return;
    w->setProperty("night", on);
    w->setPalette(on ? palette(kDark) : QPalette());
    w->setStyleSheet(on ? sheet(kDark) : QString()); // goes before the one of the application, which may change meanwhile
}

const Colours &of(const QWidget *w)
{
    for (; w; w = w->parentWidget()) // a menu belongs to its button
        if (w->property("night").toBool())
            return kDark;
    return s_now;
}

static void apply()
{
    bool dark = s_mode == Mode::Dark;
    if (s_mode == Mode::System)
        dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    s_now = dark ? kDark : kLight;
    QApplication::setPalette(palette(s_now));
    qApp->setStyleSheet(sheet(s_now));
}

void setMode(Mode m)
{
    static bool started = false;
    s_mode = m;
    auto *hints = QGuiApplication::styleHints();
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0) // the title bar follows too
    if (m == Mode::System)
        hints->unsetColorScheme();
    else
        hints->setColorScheme(m == Mode::Dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
#endif
    if (!started) {
        started = true;
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        QObject::connect(hints, &QStyleHints::colorSchemeChanged, qApp, [] {
            if (s_mode == Mode::System)
                apply();
        });
    }
    apply();
}

// Drawn on a 24 x 24 grid. M L C Z as in SVG, O cx cy r is a circle, R x y w h r a rounded box;
// a part that starts with F is filled, the others are lines.
static QStringList drawing(const QString &name)
{
    static const QHash<QString, QStringList> all{
        {QStringLiteral("sidebar"), {QStringLiteral("R 3 4.5 18 15 3"), QStringLiteral("M 9.5 4.5 L 9.5 19.5")}},
        {QStringLiteral("sidebar-right"), {QStringLiteral("R 3 4.5 18 15 3"), QStringLiteral("M 14.5 4.5 L 14.5 19.5")}},
        {QStringLiteral("live"), {QStringLiteral("R 2.5 6 13 12 3"), QStringLiteral("M 15.5 10.5 L 21.5 7 L 21.5 17 L 15.5 13.5")}},
        {QStringLiteral("recordings"), {QStringLiteral("O 12 12 9"), QStringLiteral("M 12 7 L 12 12 L 15.5 14")}},
        {QStringLiteral("events"), {QStringLiteral("R 3 4 8 6.5 1.6"), QStringLiteral("R 3 13.5 8 6.5 1.6"), QStringLiteral("M 14.5 6 L 21 6"), QStringLiteral("M 14.5 9 L 18.5 9"), QStringLiteral("M 14.5 15.5 L 21 15.5"), QStringLiteral("M 14.5 18.5 L 18.5 18.5")}},
        {QStringLiteral("recorder"), {QStringLiteral("R 3 4 18 7 2"), QStringLiteral("R 3 13 18 7 2"), QStringLiteral("F O 7 7.5 1.1"), QStringLiteral("F O 7 16.5 1.1"), QStringLiteral("M 12 7.5 L 17.5 7.5"), QStringLiteral("M 12 16.5 L 17.5 16.5")}},
        {QStringLiteral("settings"), {QStringLiteral("M 3 7 L 11 7"), QStringLiteral("M 17 7 L 21 7"), QStringLiteral("O 14 7 2.6"), QStringLiteral("M 3 17 L 7 17"), QStringLiteral("M 13 17 L 21 17"), QStringLiteral("O 10 17 2.6")}},
        {QStringLiteral("light"), {QStringLiteral("O 12 12 4"), QStringLiteral("M 12 2.5 L 12 4.5"), QStringLiteral("M 12 19.5 L 12 21.5"), QStringLiteral("M 2.5 12 L 4.5 12"), QStringLiteral("M 19.5 12 L 21.5 12"), QStringLiteral("M 5.3 5.3 L 6.7 6.7"), QStringLiteral("M 17.3 17.3 L 18.7 18.7"), QStringLiteral("M 5.3 18.7 L 6.7 17.3"), QStringLiteral("M 17.3 6.7 L 18.7 5.3")}},
        {QStringLiteral("dark"), {QStringLiteral("M 20.5 14.5 C 14.5 17 7.5 12 9.5 3.7 C 4 5.5 1.8 12 5 16.6 C 8.6 21.8 17.5 21.5 20.5 14.5 Z")}},
        {QStringLiteral("system"), {QStringLiteral("R 2.5 4 19 13 2.5"), QStringLiteral("M 8 20.5 L 16 20.5"), QStringLiteral("M 12 17 L 12 20.5")}},
        {QStringLiteral("play"), {QStringLiteral("F M 7.5 4.8 C 7.5 4 8.4 3.6 9 4 L 19.2 11.2 C 19.8 11.6 19.8 12.4 19.2 12.8 L 9 20 C 8.4 20.4 7.5 20 7.5 19.2 Z")}},
        {QStringLiteral("pause"), {QStringLiteral("F R 6.2 4.5 4 15 1.4"), QStringLiteral("F R 13.8 4.5 4 15 1.4")}},
        {QStringLiteral("previous"), {QStringLiteral("M 6 5 L 6 19"), QStringLiteral("F M 19 6 L 19 18 L 10 12 Z")}},
        {QStringLiteral("next"), {QStringLiteral("M 18 5 L 18 19"), QStringLiteral("F M 5 6 L 5 18 L 14 12 Z")}},
        {QStringLiteral("back"), {QStringLiteral("M 11.5 6 L 5.5 12 L 11.5 18"), QStringLiteral("M 18.5 6 L 12.5 12 L 18.5 18")}},
        {QStringLiteral("forward"), {QStringLiteral("M 12.5 6 L 18.5 12 L 12.5 18"), QStringLiteral("M 5.5 6 L 11.5 12 L 5.5 18")}},
        {QStringLiteral("sound"), {QStringLiteral("F M 3 9.5 L 6.5 9.5 L 11.5 5 L 11.5 19 L 6.5 14.5 L 3 14.5 Z"), QStringLiteral("M 15 9 C 16.6 10.7 16.6 13.3 15 15"), QStringLiteral("M 17.8 6.2 C 21 9.4 21 14.6 17.8 17.8")}},
        {QStringLiteral("muted"), {QStringLiteral("F M 3 9.5 L 6.5 9.5 L 11.5 5 L 11.5 19 L 6.5 14.5 L 3 14.5 Z"), QStringLiteral("M 15.5 9.5 L 20.5 14.5"), QStringLiteral("M 20.5 9.5 L 15.5 14.5")}},
        {QStringLiteral("boxes"), {QStringLiteral("M 3.5 8 L 3.5 5.5 C 3.5 4.4 4.4 3.5 5.5 3.5 L 8 3.5"), QStringLiteral("M 16 3.5 L 18.5 3.5 C 19.6 3.5 20.5 4.4 20.5 5.5 L 20.5 8"), QStringLiteral("M 20.5 16 L 20.5 18.5 C 20.5 19.6 19.6 20.5 18.5 20.5 L 16 20.5"), QStringLiteral("M 8 20.5 L 5.5 20.5 C 4.4 20.5 3.5 19.6 3.5 18.5 L 3.5 16"), QStringLiteral("O 12 9.5 2.2"), QStringLiteral("M 7.8 16.5 C 8.3 12.9 15.7 12.9 16.2 16.5")}},
        {QStringLiteral("save"), {QStringLiteral("M 12 3.5 L 12 14.5"), QStringLiteral("M 7.5 10.5 L 12 15 L 16.5 10.5"), QStringLiteral("M 4 16.5 L 4 18.5 C 4 19.6 4.9 20.5 6 20.5 L 18 20.5 C 19.1 20.5 20 19.6 20 18.5 L 20 16.5")}},
        {QStringLiteral("add"), {QStringLiteral("M 12 5 L 12 19"), QStringLiteral("M 5 12 L 19 12")}},
        {QStringLiteral("check"), {QStringLiteral("M 5 12.5 L 10 17.5 L 19.5 7")}},
        {QStringLiteral("edit"), {QStringLiteral("R 3.5 3.5 10 10 2"), QStringLiteral("R 16.5 3.5 4 10 1.6"), QStringLiteral("R 3.5 16.5 17 4 1.6")}},
        {QStringLiteral("trash"), {QStringLiteral("M 4 6.5 L 20 6.5"), QStringLiteral("M 9 6.5 L 9 4 L 15 4 L 15 6.5"), QStringLiteral("M 6 6.5 L 7 20 L 17 20 L 18 6.5")}},
        {QStringLiteral("cut"), {QStringLiteral("O 6 6.5 2.7"), QStringLiteral("O 6 17.5 2.7"), QStringLiteral("M 8.2 8.1 L 20 18.5"), QStringLiteral("M 8.2 15.9 L 20 5.5")}},
        {QStringLiteral("split"), {QStringLiteral("M 12 3 L 12 21"), QStringLiteral("M 8.5 6.5 L 4 6.5 L 4 17.5 L 8.5 17.5"), QStringLiteral("M 15.5 6.5 L 20 6.5 L 20 17.5 L 15.5 17.5")}},
        {QStringLiteral("undo"), {QStringLiteral("M 8 4.5 L 3.5 9 L 8 13.5"), QStringLiteral("M 3.5 9 L 14.5 9 C 21.5 9 21.5 19 14.5 19 L 9 19")}},
        {QStringLiteral("redo"), {QStringLiteral("M 16 4.5 L 20.5 9 L 16 13.5"), QStringLiteral("M 20.5 9 L 9.5 9 C 2.5 9 2.5 19 9.5 19 L 15 19")}},
        {QStringLiteral("names"), {QStringLiteral("R 3 4.5 18 15 2.5"), QStringLiteral("F R 6 7.5 8.5 3.6 1.2")}},
        {QStringLiteral("full"), {QStringLiteral("M 4 9 L 4 4 L 9 4"), QStringLiteral("M 15 4 L 20 4 L 20 9"), QStringLiteral("M 20 15 L 20 20 L 15 20"), QStringLiteral("M 9 20 L 4 20 L 4 15")}},
        {QStringLiteral("mic"), {QStringLiteral("F M 12 3 C 9.8 3 9 4.6 9 6 L 9 11 C 9 12.6 10 14 12 14 C 14 14 15 12.6 15 11 L 15 6 C 15 4.6 14.2 3 12 3 Z"), QStringLiteral("M 5.5 11 C 5.5 15 8 17.5 12 17.5 C 16 17.5 18.5 15 18.5 11"), QStringLiteral("M 12 17.5 L 12 21")}},
        {QStringLiteral("about"), {QStringLiteral("O 12 12 9"), QStringLiteral("M 12 11 L 12 16.5"), QStringLiteral("F O 12 7.8 1.2")}},
        {QStringLiteral("help"), {QStringLiteral("O 12 12 9"), QStringLiteral("M 9.4 9.6 C 9.4 8.1 10.5 7.1 12 7.1 C 13.5 7.1 14.6 8.1 14.6 9.5 C 14.6 11.3 12 11.5 12 13.6"), QStringLiteral("F O 12 16.7 1.2")}},
        {QStringLiteral("close"), {QStringLiteral("M 6.5 6.5 L 17.5 17.5"), QStringLiteral("M 17.5 6.5 L 6.5 17.5")}},
        {QStringLiteral("follow"), {QStringLiteral("O 12 12 7"), QStringLiteral("F O 12 12 2.2"), QStringLiteral("M 12 2 L 12 6"), QStringLiteral("M 12 18 L 12 22"), QStringLiteral("M 2 12 L 6 12"), QStringLiteral("M 18 12 L 22 12")}},
        {QStringLiteral("left"), {QStringLiteral("M 14.5 6 L 8.5 12 L 14.5 18")}},
        {QStringLiteral("right"), {QStringLiteral("M 9.5 6 L 15.5 12 L 9.5 18")}},
        {QStringLiteral("down"), {QStringLiteral("M 6 9.5 L 12 15.5 L 18 9.5")}},
        {QStringLiteral("up"), {QStringLiteral("M 6 15 L 12 9 L 18 15")}},
        {QStringLiteral("zoom"), {QStringLiteral("O 10.5 10.5 6.5"), QStringLiteral("M 15.4 15.4 L 20.5 20.5"), QStringLiteral("M 7.8 10.5 L 13.2 10.5"), QStringLiteral("M 10.5 7.8 L 10.5 13.2")}},
        {QStringLiteral("bulb"), {QStringLiteral("O 12 10 6"), QStringLiteral("M 9.5 17 L 14.5 17"), QStringLiteral("M 10.5 20.5 L 13.5 20.5")}},
        {QStringLiteral("siren"), {QStringLiteral("M 5 19.5 L 19 19.5"), QStringLiteral("M 7.5 19.5 L 7.5 13.5 L 9.5 10.5 L 14.5 10.5 L 16.5 13.5 L 16.5 19.5"), QStringLiteral("M 12 3 L 12 6"), QStringLiteral("M 4.5 6 L 6.5 8"), QStringLiteral("M 19.5 6 L 17.5 8")}},
        {QStringLiteral("bulbs"), {QStringLiteral("O 8.5 9 4.8"), QStringLiteral("M 6.5 15.5 L 10.5 15.5"), QStringLiteral("M 7.5 18.5 L 9.5 18.5"), QStringLiteral("M 15.2 4.6 L 18 5.6 L 19.8 8.2 L 19.6 11 L 17.6 13.2 L 15.6 13.8"), QStringLiteral("M 15 16.5 L 18 16.5")}},
        {QStringLiteral("sirens"), {QStringLiteral("M 2.5 19.5 L 21.5 19.5"), QStringLiteral("M 4 19.5 L 4 14 L 5.5 11.5 L 9 11.5 L 10.5 14 L 10.5 19.5"), QStringLiteral("M 13.5 19.5 L 13.5 14 L 15 11.5 L 18.5 11.5 L 20 14 L 20 19.5"), QStringLiteral("M 12 4 L 12 7.5"), QStringLiteral("M 6 5 L 7 8"), QStringLiteral("M 18 5 L 17 8")}},
        {QStringLiteral("window"), {QStringLiteral("R 3.5 8.5 12 12 2"), QStringLiteral("M 9 8 L 9 5.5 C 9 4.2 9.8 3.5 11 3.5 L 18.5 3.5 C 19.8 3.5 20.5 4.2 20.5 5.5 L 20.5 13 C 20.5 14.3 19.8 15 18.5 15 L 16 15")}},
        {QStringLiteral("pin"), {QStringLiteral("O 12 9.5 6"), QStringLiteral("F O 12 9.5 2"), QStringLiteral("M 7.6 13.8 L 12 21 L 16.4 13.8")}},
        {QStringLiteral("strip"), {QStringLiteral("R 3 4.5 18 8.5 2"), QStringLiteral("M 3 18.5 L 21 18.5"), QStringLiteral("M 8 16.5 L 8 20.5"), QStringLiteral("M 16 16.5 L 16 20.5")}},
        {QStringLiteral("say"), {QStringLiteral("M 5.5 4.5 L 18.5 4.5 C 19.9 4.5 20.5 5.3 20.5 6.5 L 20.5 14 C 20.5 15.3 19.9 16 18.5 16 L 11 16 L 6.5 20 L 6.5 16 L 5.5 16 C 4.1 16 3.5 15.3 3.5 14 L 3.5 6.5 C 3.5 5.3 4.1 4.5 5.5 4.5 Z"), QStringLiteral("M 10.3 7.8 L 14.5 10.2 L 10.3 12.7 Z")}},
        {QStringLiteral("camera"), {QStringLiteral("R 3 7 18 12.5 2.5"), QStringLiteral("O 12 13.2 3.6"), QStringLiteral("M 8.5 7 L 10 4.5 L 14 4.5 L 15.5 7")}},
        {QStringLiteral("person"), {QStringLiteral("F O 12 7.2 4.2"), QStringLiteral("F M 4 20.5 C 4 11 20 11 20 20.5 Z")}},
        {QStringLiteral("vehicle"), {QStringLiteral("F M 2.5 16.5 L 2.5 12.5 C 2.5 11.6 3 11 4 10.8 L 6 10.3 L 8 6.8 C 8.4 6.2 8.8 6 9.5 6 L 15 6 C 15.7 6 16.2 6.2 16.6 6.8 L 18.8 10.3 C 20.6 10.6 21.5 11.4 21.5 13 L 21.5 16.5 Z"), QStringLiteral("F O 7.2 17 2.4"), QStringLiteral("F O 16.8 17 2.4")}},
        {QStringLiteral("animal"), {QStringLiteral("F M 12 11.5 C 9 11.5 6.5 15.3 6.5 17.8 C 6.5 21.4 10 19.8 12 19.8 C 14 19.8 17.5 21.4 17.5 17.8 C 17.5 15.3 15 11.5 12 11.5 Z"), QStringLiteral("F O 4.8 11.6 2.1"), QStringLiteral("F O 9 6.4 2.3"), QStringLiteral("F O 15 6.4 2.3"), QStringLiteral("F O 19.2 11.6 2.1")}},
        {QStringLiteral("motion"), {QStringLiteral("F O 5.5 12 2.4"), QStringLiteral("M 10.5 7.5 C 13 10 13 14 10.5 16.5"), QStringLiteral("M 14.5 4.5 C 18.8 8.6 18.8 15.4 14.5 19.5")}},
        {QStringLiteral("bell"), {QStringLiteral("F M 12 3 C 8 3 6.3 6 6.3 9.5 L 6.3 13.5 L 4 17.2 L 20 17.2 L 17.7 13.5 L 17.7 9.5 C 17.7 6 16 3 12 3 Z"), QStringLiteral("F O 12 19.6 2")}},
        {QStringLiteral("package"), {QStringLiteral("R 3.5 5 17 14.5 2"), QStringLiteral("M 3.5 10 L 20.5 10"), QStringLiteral("M 12 5 L 12 10")}},
        {QStringLiteral("zone"), {QStringLiteral("M 12 3 L 12 7"), QStringLiteral("M 12 17 L 12 21"), QStringLiteral("M 4 12 L 19.5 12"), QStringLiteral("M 15 7.5 L 19.5 12 L 15 16.5")}},
        {QStringLiteral("grid"), {QStringLiteral("R 3.5 3.5 7 7 1.6"), QStringLiteral("R 13.5 3.5 7 7 1.6"), QStringLiteral("R 3.5 13.5 7 7 1.6"), QStringLiteral("R 13.5 13.5 7 7 1.6")}},
    };
    return all.value(name);
}

static void draw(QPainter &p, const QString &name, const QRectF &r, const QColor &colour)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double side = qMin(r.width(), r.height());
    p.translate(r.center() - QPointF(side / 2, side / 2));
    p.scale(side / 24, side / 24);
    for (const QString &part : drawing(name)) {
        QStringList w = part.split(u' ');
        const bool filled = w.first() == u"F";
        if (filled)
            w.removeFirst();
        QPainterPath path;
        for (int i = 0; i < w.size();) {
            const QChar op = w[i++].at(0);
            const auto n = [&] { return w.value(i++).toDouble(); };
            const auto pt = [&] { const double x = n(); return QPointF(x, n()); };
            if (op == u'M') path.moveTo(pt());
            else if (op == u'L') path.lineTo(pt());
            else if (op == u'C') { const QPointF a = pt(), b = pt(); path.cubicTo(a, b, pt()); }
            else if (op == u'Z') path.closeSubpath();
            else if (op == u'O') { const QPointF c = pt(); const double q = n(); path.addEllipse(c, q, q); }
            else if (op == u'R') { const QPointF a = pt(), s = pt(); const double q = n(); path.addRoundedRect(QRectF(a, QSizeF(s.x(), s.y())), q, q); }
        }
        if (filled) {
            p.fillPath(path, colour);
        } else {
            p.setPen(QPen(colour, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
    }
    p.restore();
}

// Painted when shown rather than kept as pictures, so a change of theme needs no new icons.
class Engine : public QIconEngine
{
public:
    Engine(QString name, QColor fixed, const QWidget *on) : m_name(std::move(name)), m_fixed(fixed), m_on(on) {}
    void paint(QPainter *p, const QRect &r, QIcon::Mode mode, QIcon::State state) override
    {
        const Colours &all = of(m_on);
        QColor c = m_fixed.isValid() ? m_fixed : state == QIcon::On ? all.accentText : all.text;
        if (mode == QIcon::Disabled)
            c.setAlphaF(0.4f);
        draw(*p, m_name, r, c);
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap out(size);
        out.fill(Qt::transparent);
        QPainter p(&out);
        paint(&p, QRect(QPoint(), size), mode, state);
        return out;
    }
    QIconEngine *clone() const override { return new Engine(m_name, m_fixed, m_on); }

private:
    QString m_name;
    QColor m_fixed;
    QPointer<const QWidget> m_on;
};

QIcon icon(const QString &name, const QColor &fixed) { return QIcon(new Engine(name, fixed, nullptr)); }
QIcon icon(const QString &name, const QWidget *on) { return QIcon(new Engine(name, {}, on)); }

QString tip(const QString &text) { return Qt::mightBeRichText(text) ? QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped()) : text; }

} // namespace theme
