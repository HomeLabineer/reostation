// SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "SettingsPage.h"
#include "ZoneEditor.h"
#include "CarePanel.h"
#include "CopySettings.h"
#include "WeekEditor.h"
#include "Async.h"
#include "PinLock.h"
#include "Theme.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QApplication>
#include <QVBoxLayout>

using device::Field;

// Turning the wheel to read on must not change what the pointer happens to pass over.
class NoWheel : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() != QEvent::Wheel)
            return false;
        e->ignore();
        return true;
    }
};

static QLabel *text(const QString &t, const char *kind = nullptr)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (kind)
        l->setObjectName(QString::fromLatin1(kind));
    return l;
}

SettingsPage::SettingsPage(QWidget *program, QWidget *parent) : QWidget(parent), m_program(program)
{
    m_list = new QListWidget;
    m_list->setFixedWidth(210);
    m_list->setAccessibleName(tr("Settings categories"));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->viewport()->setAutoFillBackground(false);

    m_bar = new QWidget;
    auto *bar = new QHBoxLayout(m_bar);
    bar->setContentsMargins(4, 6, 12, 0);
    m_barText = text({}, "muted");
    m_undo = new QPushButton(tr("Discard changes"));
    m_save = new QPushButton(tr("Save"));
    m_save->setProperty("primary", true);
    bar->addWidget(m_barText, 1);
    bar->addWidget(m_undo);
    bar->addWidget(m_save);
    connect(m_undo, &QPushButton::clicked, this, [this] {
        m_changes.clear();
        show(m_page);
    });
    connect(m_save, &QPushButton::clicked, this, &SettingsPage::save);

    auto *right = new QVBoxLayout;
    right->addWidget(m_scroll, 1);
    right->addWidget(m_bar);
    m_inside = new QWidget;
    auto *all = new QHBoxLayout(m_inside);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(14);
    all->addWidget(m_list);
    all->addLayout(right, 1);
    m_lock = new PinLock;
    m_lock->hide();
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_inside);
    outer->addWidget(m_lock);
    connect(m_lock, &PinLock::opened, this, [this] {
        m_lock->hide();
        m_inside->show();
        m_idle->start();
        if (m_waiting)
            load();
    });
    // Someone who walks away from an open settings page leaves it locked.
    m_idle = new QTimer(this);
    m_idle->setInterval(5 * 60 * 1000);
    m_idle->setSingleShot(true);
    connect(m_idle, &QTimer::timeout, this, [this] {
        if (m_copying) { // unlike the others it changes cameras by itself, so it isn't left open either
            m_copying->giveUp();
            lock();
        } else if (QApplication::activeModalWidget() || m_saving)
            m_idle->start();
        else
            lock();
    });
    qApp->installEventFilter(this);

    m_program->setParent(this);
    m_program->hide();
    setCameras({});
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *now, QListWidgetItem *before) {
        if (!now || now->data(Qt::UserRole).toInt() == m_what)
            return;
        // By number: asking takes time, and the list may be made anew meanwhile.
        const int to = now->data(Qt::UserRole).toInt(), from = before ? before->data(Qt::UserRole).toInt() : int(Program);
        if (!leave()) {
            // Not from inside the signal: the list is still busy with the click.
            QMetaObject::invokeMethod(this, [this, from] {
                for (int i = 0; i < m_list->count(); ++i)
                    if (m_list->item(i)->data(Qt::UserRole).toInt() == from)
                        m_list->setCurrentRow(i);
            }, Qt::QueuedConnection);
            return;
        }
        m_what = to;
        load();
    });
}

void SettingsPage::setPin(const QString &sealed)
{
    m_pin = sealed;
    m_lock->setSealed(sealed);
    if (sealed.isEmpty()) {
        m_idle->stop();
        m_lock->hide();
        m_inside->show();
    } else if (isVisible()) {
        m_idle->start();
    }
}

bool SettingsPage::locked() const { return !m_pin.isEmpty() && m_inside->isHidden(); }

void SettingsPage::lock()
{
    m_idle->stop();
    if (m_pin.isEmpty())
        return;
    m_inside->hide();
    m_lock->reset();
    m_lock->show();
    if (isVisible())
        m_lock->setFocus();
}

bool SettingsPage::eventFilter(QObject *, QEvent *e)
{
    if (m_idle->isActive() && (e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonPress || e->type() == QEvent::KeyPress || e->type() == QEvent::Wheel))
        m_idle->start();
    return false;
}

Device SettingsPage::device() const { return m_what == Program ? Device() : devices::get(m_what >= 0 ? devices::numberOf(m_what) : m_what == Recorder ? 0 : -10 - m_what); }

void SettingsPage::setCameras(const QList<Camera> &cams)
{
    const auto all = devices::all();
    m_lock->setPassword(all.isEmpty() ? QString() : all.first().ep.password);
    m_cams = cams;
    m_changes.clear();
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    const auto add = [this](const QString &name, int what) {
        auto *i = new QListWidgetItem(name, m_list);
        i->setData(Qt::UserRole, what);
        if (what == m_what)
            m_list->setCurrentItem(i);
        return i;
    };
    add(tr("ReoStation"), Program);
    for (const Device &d : all) {
        if (auto *i = add(d.single ? tr("%1: System").arg(d.name) : all.size() > 1 ? d.name : tr("Recorder"), recorder(d.number)); all.size() > 1 && !d.single) {
            QFont f = i->font();
            f.setWeight(QFont::DemiBold);
            i->setFont(f);
            i->setToolTip(tr("Recorder"));
        }
        for (const Camera &c : cams) {
            if (devices::numberOf(c.channel) != d.number)
                continue;
            auto *i = add(all.size() > 1 && !d.single ? QStringLiteral("    ") + c.name : c.name, c.channel);
            if (!c.online) {
                i->setFlags(i->flags() & ~Qt::ItemIsEnabled);
                i->setToolTip(tr("Offline"));
            }
        }
    }
    if (!m_list->currentItem()) {
        m_what = Program;
        m_list->setCurrentRow(0);
    }
    load();
}

void SettingsPage::setOnline(int channel, bool on)
{
    for (Camera &c : m_cams)
        if (c.channel == channel)
            c.online = on;
    for (int i = 0; i < m_list->count(); ++i)
        if (auto *one = m_list->item(i); one->data(Qt::UserRole).toInt() == channel) {
            one->setFlags(on ? one->flags() | Qt::ItemIsEnabled : one->flags() & ~Qt::ItemIsEnabled);
            one->setToolTip(on ? QString() : tr("Offline"));
        }
}

void SettingsPage::open(int what)
{
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toInt() == what) {
            if (what == m_what && !changes())
                load(); // somebody else may have changed things since
            m_list->setCurrentRow(i);
        }
}

int SettingsPage::changes() const
{
    int n = 0;
    for (const auto &c : m_changes)
        n += int(c.size());
    return n;
}

bool SettingsPage::leave()
{
    if (m_saving)
        return false;
    if (locked()) { // whoever can't open it can still go elsewhere; what was typed is dropped
        if (changes()) {
            m_changes.clear();
            show(m_page);
        }
        return true;
    }
    if (changes()
        && QMessageBox::question(this, tr("Discard your changes?"), tr("You have unsaved changes on this page."),
                                 QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
        return false;
    if (changes()) {
        m_changes.clear();
        show(m_page);
    }
    return true;
}

CarePanel *SettingsPage::care() const { return m_scroll->widget() ? m_scroll->widget()->findChild<CarePanel *>() : nullptr; }

void SettingsPage::takeProgram()
{
    if (m_scroll->widget() != m_program)
        return;
    m_scroll->takeWidget();
    m_program->setParent(this);
    m_program->hide();
}

void SettingsPage::say(const QString &t)
{
    takeProgram();
    auto *l = text(t, "muted");
    l->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(l);
}

void SettingsPage::load()
{
    const int request = ++m_request;
    m_page = {};
    m_changes.clear();
    m_waiting = locked() && m_what != Program; // asks once it is opened
    m_loading = m_what != Program && !m_waiting;
    updateBar();
    if (m_what == Program) {
        if (m_scroll->widget() != m_program) {
            m_scroll->setWidget(m_program);
            m_program->show();
        }
        return;
    }
    if (m_waiting)
        return;
    say(isRecorder(m_what) && !device().single ? tr("Loading from the recorder…") : tr("Contacting the camera…"));
    int any = -1;
    for (const Camera &c : std::as_const(m_cams))
        if (c.online && any < 0 && devices::numberOf(c.channel) == device().number)
            any = c.channel;
    runAsync(this, [d = device(), what = isRecorder(m_what) ? -1 : m_what, any] {
        NvrHttp http(d.ep, d.cert);
        return device::load(http, what, any, d.single);
    }, [this, request](const device::Page &p) {
        if (request != m_request)
            return;
        m_loading = false;
        m_page = p;
        show(p);
    }, [this, request](const QString &e) {
        if (request != m_request)
            return;
        m_loading = false;
        say(tr("Couldn't load the settings.\n%1").arg(e));
    });
}

void SettingsPage::show(const device::Page &page)
{
    if (m_what == Program)
        return;
    const int scrolled = m_scroll->verticalScrollBar()->value();
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("scrollBody"));
    auto *all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 12, 12);
    all->setSpacing(14);
    const Device on = device();
    QString name = on.single ? tr("%1: System").arg(on.name) : devices::all().size() > 1 ? on.name : tr("Recorder");
    for (const Camera &c : std::as_const(m_cams))
        if (c.channel == m_what)
            name = c.name;
    auto *head = new QHBoxLayout;
    head->addWidget(text(name, "heading"), 1);
    if (!isRecorder(m_what) && std::any_of(m_cams.begin(), m_cams.end(), [&](const Camera &c) { return c.channel != m_what && !devices::secondLens(c.channel); })) {
        m_copy = new QPushButton(tr("Copy to other cameras…"));
        m_copy->setObjectName(QStringLiteral("copySettings"));
        connect(m_copy, &QPushButton::clicked, this, &SettingsPage::copy);
        head->addWidget(m_copy);
    }
    all->addLayout(head);
    QGridLayout *grid = nullptr;
    QString title;
    int row = 0;
    for (int i = 0; i < page.groups.size(); ++i) {
        const auto &g = page.groups[i];
        if (!grid || g.title != title) {
            title = g.title;
            auto *card = new QFrame;
            card->setObjectName(QStringLiteral("card"));
            auto *box = new QVBoxLayout(card);
            box->setContentsMargins(18, 16, 18, 18);
            box->setSpacing(12);
            box->addWidget(text(title, "title"));
            grid = new QGridLayout;
            grid->setHorizontalSpacing(24);
            grid->setVerticalSpacing(10);
            grid->setColumnStretch(0, 1);
            grid->setColumnStretch(1, 1);
            box->addLayout(grid);
            all->addWidget(card);
            row = 0;
        }
        // Hours belong to the switch above them and only matter while it is on.
        QCheckBox *master = nullptr;
        for (const Field &f : g.fields) {
            auto *label = new QWidget;
            auto *lines = new QVBoxLayout(label);
            lines->setContentsMargins(f.kind == Field::Hours && master ? 18 : 0, 4, 0, 4);
            lines->setSpacing(1);
            auto *l = text(f.label);
            lines->addWidget(l);
            if (!f.hint.isEmpty())
                lines->addWidget(text(f.hint, "muted"));
            QWidget *e = editor(i, f);
            e->setAccessibleName(f.label);
            e->setObjectName(g.aiType.isEmpty() || f.kind != Field::Zone ? f.path : f.path + u'.' + g.aiType);
            grid->addWidget(label, row, 0);
            grid->addWidget(e, row++, 1, Qt::AlignVCenter);
            if (f.kind == Field::Hours && master) {
                for (QWidget *w : {label, e}) {
                    w->setVisible(master->isChecked());
                    connect(master, &QCheckBox::toggled, w, &QWidget::setVisible);
                }
            } else if (f.kind == Field::Switch && (f.path == u"scheduleEnable" || f.path == u"enable")) {
                master = qobject_cast<QCheckBox *>(e);
            }
        }
        if (g.command == u"Mask")
            grid->addWidget(text(tr("Use a privacy mask to hide areas such as a neighbor's window. To stop alerts without hiding anything, use a detection zone instead."), "muted"), row++, 0, 1, 2);
        if (!g.wide && title == tr("Alerts") && i + 1 == page.groups.size()) {
            grid->addWidget(text(on.single ? tr("Phone, email and FTP alerts also need to be turned on in this camera's system settings.") : tr("Phone, email, FTP and beep alerts also need to be turned on in the recorder's settings."), "muted"), row++, 0, 1, 2);
        }
    }
    if (page.groups.isEmpty())
        all->addWidget(text(tr("This device's settings can't be changed here."), "muted"));
    else if (!page.missing.isEmpty())
        all->addWidget(text(tr("Couldn't load some settings: %1.").arg(page.missing.join(QStringLiteral(", "))), "muted"));
    if (isRecorder(m_what)) {
        auto *care = new CarePanel(device());
        connect(care, &CarePanel::message, this, &SettingsPage::message);
        all->addWidget(care);
    } else if (!on.single) {
        auto *card = new QFrame;
        card->setObjectName(QStringLiteral("card"));
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(18, 16, 18, 18);
        box->setSpacing(12);
        box->addWidget(text(tr("Restart"), "title"));
        auto *line = new QHBoxLayout;
        line->addWidget(text(tr("Try this if the camera freezes or has no picture. Only this camera goes offline, for a minute or two."), "muted"), 1);
        auto *b = new QPushButton(tr("Restart camera…"));
        b->setObjectName(QStringLiteral("restartCamera"));
        connect(b, &QPushButton::clicked, this, [this] { emit restartRequested(m_what); });
        line->addWidget(b);
        box->addLayout(line);
        all->addWidget(card);
    }
    all->addStretch();
    takeProgram();
    m_scroll->setWidget(body);
    body->show();
    QMetaObject::invokeMethod(body, [this, scrolled] { m_scroll->verticalScrollBar()->setValue(scrolled); }, Qt::QueuedConnection);
    updateBar();
}

// "18-6" as two lists beside "Never", "All day" and "Between"; different days are left alone.
class HoursEdit : public QWidget
{
public:
    HoursEdit(const QString &title, const QString &now, NoWheel *still, std::function<void(const QString &)> changed)
    {
        auto *box = new QHBoxLayout(this);
        box->setContentsMargins(0, 0, 0, 0);
        auto *kind = new QComboBox, *from = new QComboBox, *to = new QComboBox;
        kind->addItem(SettingsPage::tr("Never"), QString());
        kind->addItem(SettingsPage::tr("All day"), QStringLiteral("0-24"));
        kind->addItem(SettingsPage::tr("Set hours"), QStringLiteral("-"));
        const bool table = now.size() == 168;
        m_table = table ? now : device::tableOf(now == u"days" ? QString() : now);
        if (now == u"days")
            kind->addItem(SettingsPage::tr("Keep the current daily schedule"), now);
        else
            kind->addItem(SettingsPage::tr("Custom daily schedule"), QStringLiteral("week"));
        auto *week = new QPushButton(SettingsPage::tr("Edit hours…"));
        week->setObjectName(QStringLiteral("week"));
        for (int h = 0; h <= 24; ++h) {
            const QString t = QStringLiteral("%1:00").arg(h, 2, 10, QLatin1Char('0'));
            if (h < 24)
                from->addItem(t, h);
            if (h > 0)
                to->addItem(t, h);
        }
        const bool between = now.contains(u'-') && now != u"0-24";
        kind->setCurrentIndex(kind->findData(between ? QStringLiteral("-") : table ? QStringLiteral("week") : now));
        from->setCurrentIndex(between ? now.section(u'-', 0, 0).toInt() : 18);
        to->setCurrentIndex((between ? now.section(u'-', 1).toInt() : 6) - 1);
        from->setAccessibleName(SettingsPage::tr("From"));
        to->setAccessibleName(SettingsPage::tr("Until"));
        const auto tell = [=, this] {
            const bool hours = kind->currentData().toString() == u"-";
            from->setVisible(hours);
            to->setVisible(hours);
            const bool days = kind->currentData().toString() == u"week";
            week->setVisible(days);
            if (days)
                return device::hoursOf(m_table) == u"days" ? m_table : device::hoursOf(m_table);
            const int a = from->currentData().toInt(), b = to->currentData().toInt();
            return !hours ? kind->currentData().toString() : a == b || (a == 0 && b == 24) ? QStringLiteral("0-24") : QStringLiteral("%1-%2").arg(a).arg(b);
        };
        tell();
        for (QComboBox *c : {kind, from, to}) {
            c->installEventFilter(still);
            box->addWidget(c);
            connect(c, &QComboBox::activated, this, [=, this] {
                const bool was = week->isVisible();
                const QString v = tell();
                if (week->isVisible() && !was)
                    week->click(); // that is what it was chosen for
                else
                    changed(v);
                if (!week->isVisible())
                    m_table = device::tableOf(v); // the week begins with what was chosen before
            });
        }
        box->addWidget(week);
        connect(week, &QPushButton::clicked, this, [=, this] {
            auto *d = new WeekEditor(title, m_table, device::firstDay, this);
            d->setAttribute(Qt::WA_DeleteOnClose);
            connect(d, &QDialog::accepted, this, [=, this] {
                m_table = d->table();
                changed(tell());
            });
            d->open();
        });
        box->addStretch();
    }

private:
    QString m_table; // the week, for days that differ
};

QWidget *SettingsPage::editor(int group, const Field &f)
{
    static auto *still = new NoWheel(qApp);
    const QJsonValue now = m_changes.value(group).value(f.path, f.value);
    const auto set = [this, group, f](const QJsonValue &v) { change(group, f, v); };
    switch (f.kind) {
    case Field::Switch: {
        auto *w = new QCheckBox;
        w->setChecked(now.toInt() || now.toBool());
        connect(w, &QCheckBox::toggled, this, [set](bool on) { set(on ? 1 : 0); });
        return w;
    }
    case Field::Choice: {
        auto *w = new QComboBox;
        for (int i = 0; i < f.choices.size(); ++i) {
            w->addItem(f.choices[i].second);
            if (f.choices[i].first == now)
                w->setCurrentIndex(i);
        }
        w->installEventFilter(still);
        connect(w, &QComboBox::activated, this, [set, f](int i) { set(f.choices[i].first); });
        return w;
    }
    case Field::Number: {
        if (f.max - f.min > 255) {
            auto *w = new QSpinBox;
            w->setRange(f.min, f.max);
            w->setValue(now.toInt());
            w->setMaximumWidth(140);
            w->setButtonSymbols(QAbstractSpinBox::NoButtons);
            w->installEventFilter(still);
            connect(w, &QSpinBox::valueChanged, this, [set](int v) { set(v); });
            return w;
        }
        auto *w = new QWidget;
        auto *box = new QHBoxLayout(w);
        box->setContentsMargins(0, 0, 0, 0);
        auto *slider = new QSlider(Qt::Horizontal);
        slider->setRange(f.min, f.max);
        slider->setValue(now.toInt());
        slider->setPageStep(qMax(1, (f.max - f.min) / 10));
        slider->setAccessibleName(f.label);
        slider->installEventFilter(still);
        auto *shown = new QLabel(QString::number(now.toInt()));
        shown->setMinimumWidth(32);
        shown->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        box->addWidget(slider, 1);
        box->addWidget(shown);
        w->setFocusProxy(slider);
        connect(slider, &QSlider::valueChanged, this, [set, shown](int v) {
            shown->setText(QString::number(v));
            set(v);
        });
        return w;
    }
    case Field::Hours:
        return new HoursEdit(f.label, now.toString(), still, set);
    case Field::Info: {
        auto *l = text(now.toString(), "muted");
        return l;
    }
    case Field::Zone:
    case Field::Masks: {
        auto *w = new QWidget;
        auto *box = new QHBoxLayout(w);
        box->setContentsMargins(0, 0, 0, 0);
        auto *b = new QPushButton(tr("Draw…"));
        b->setAccessibleName(tr("Draw %1").arg(f.label));
        box->addWidget(new QLabel(ZoneEditor::summary(f, now)), 1);
        box->addWidget(b);
        w->setFocusProxy(b);
        connect(b, &QPushButton::clicked, this, [this, group, f] { draw(group, f); });
        return w;
    }
    default: {
        auto *w = new QLineEdit(now.toString());
        if (f.maxLength > 0)
            w->setMaxLength(f.maxLength);
        if (f.kind == Field::Secret) {
            w->setEchoMode(QLineEdit::Password);
            w->setPlaceholderText(tr("Leave empty to keep the current one"));
        }
        connect(w, &QLineEdit::textEdited, this, set);
        return w;
    }
    }
}

void SettingsPage::draw(int group, const Field &f)
{
    Camera cam;
    for (const Camera &c : std::as_const(m_cams))
        if (c.channel == m_what)
            cam = c;
    QList<std::pair<int, Field>> others; // zones on the same grid
    for (int i = 0; i < m_page.groups.size(); ++i)
        for (const Field &o : m_page.groups[i].fields)
            if (f.kind == Field::Zone && o.kind == Field::Zone && i != group && o.columns == f.columns && o.rows == f.rows)
                others.append({i, o});
    auto *d = new ZoneEditor(device().ep, cam, f, m_changes.value(group).value(f.path, f.value), !others.isEmpty(), this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, group, f, others, request = m_request] {
        if (request != m_request) // the page is about something else by now
            return;
        const QJsonValue v = d->value();
        change(group, f, v);
        if (d->forAll())
            for (const auto &[i, o] : others)
                change(i, o, v);
        if (f.kind == Field::Masks) // boxes only hide something while this is on
            for (const Field &on : m_page.groups[group].fields)
                if (on.path == u"enable")
                    change(group, on, v.toArray().isEmpty() ? 0 : 1);
        show(m_page);
    });
    d->open();
}

void SettingsPage::change(int group, const Field &f, const QJsonValue &v)
{
    auto &c = m_changes[group];
    if (v == f.value || (f.value.isBool() && f.value.toBool() == (v.toInt() != 0)))
        c.remove(f.path);
    else
        c[f.path] = v;
    if (c.isEmpty())
        m_changes.remove(group);
    updateBar();
}

void SettingsPage::updateBar()
{
    const int n = changes();
    m_bar->setVisible(m_what != Program && !m_loading);
    m_barText->setText(m_saving ? tr("Saving…") : n ? tr("%n unsaved change(s)", nullptr, n).replace(QStringLiteral("(s)"), n == 1 ? QString() : QStringLiteral("s")) : tr("Click Save to apply your changes."));
    m_save->setEnabled(n && !m_saving);
    m_undo->setEnabled(n && !m_saving);
    m_list->setEnabled(!m_saving);
    if (m_copy) {
        m_copy->setEnabled(!n && !m_saving);
        m_copy->setToolTip(n ? tr("Save or discard your changes first") : QString());
    }
    if (m_scroll->widget() && m_what != Program)
        m_scroll->widget()->setEnabled(!m_saving);
}

void SettingsPage::copy()
{
    for (const Camera &c : std::as_const(m_cams)) {
        if (c.channel != m_what || changes() || locked())
            continue;
        m_copying = new CopySettings(c, m_page, m_cams, this);
        m_copying->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_copying, &CopySettings::message, this, &SettingsPage::message);
        connect(m_copying, &CopySettings::copied, this, [this](bool labels, bool pictures) {
            if (labels)
                emit labelsChanged();
            if (pictures)
                emit picturesChanged();
        });
        m_copying->open();
        return;
    }
}

void SettingsPage::save()
{
    if (m_saving || !changes())
        return;
    QStringList risks;
    bool pictures = false, labels = false, clock = false;
    QString name;
    struct Job {
        device::Group group;
        device::Changes changes;
    };
    QList<Job> jobs;
    for (int i = 0; i < m_page.groups.size(); ++i) {
        const auto c = m_changes.value(i);
        if (c.isEmpty())
            continue;
        const auto &g = m_page.groups[i];
        jobs << Job{g, c};
        labels |= g.command == u"Osd";
        clock |= g.command == u"Time" || g.command == u"Ntp";
        pictures |= g.command == u"Enc" || g.command == u"NetPort";
        for (const Field &f : g.fields) {
            if (!c.contains(f.path))
                continue;
            if (!f.risk.isEmpty() && device::takesAway(f, c.value(f.path)) && !risks.contains(f.risk))
                risks << f.risk;
            if (f.kind == Field::Address) {
                const QString a = c.value(f.path).toString().trimmed();
                const QHostAddress address(a);
                if ((address.protocol() != QAbstractSocket::IPv4Protocol || a.count(u'.') != 3) && !(a.isEmpty() && f.path.startsWith(u"dns."))) {
                    emit message(tr("%1: enter a valid IP address, such as 192.168.1.20").arg(f.label));
                    return;
                }
                jobs.last().changes[f.path] = a;
            }
            if (f.path == u"osdChannel.name") {
                name = c.value(f.path).toString().trimmed();
                if (name.isEmpty()) {
                    emit message(tr("Enter a camera name."));
                    return;
                }
                jobs.last().changes[f.path] = name;
            }
        }
    }
    if (!risks.isEmpty()) {
        QMessageBox ask(QMessageBox::Question, tr("Save these changes?"), risks.join(QStringLiteral("\n\n")), QMessageBox::Cancel, this);
        auto *go = ask.addButton(tr("Save"), QMessageBox::AcceptRole);
        ask.setDefaultButton(QMessageBox::Cancel);
        ask.exec();
        if (ask.clickedButton() != go)
            return;
    }
    m_saving = true;
    updateBar();
    struct Done {
        QStringList lost;
        QString error;
    };
    runAsync(this, [device = device(), jobs] {
        NvrHttp http(device.ep, device.cert);
        Done d;
        for (const Job &j : jobs) // one that fails must not keep the others from being saved
            try {
                d.lost << device::save(http, j.group, j.changes);
            } catch (const NvrHttp::Refused &e) {
                for (const Field &f : j.group.fields)
                    if (j.changes.contains(f.path))
                        d.lost << f.label;
            } catch (const bc::Error &e) { // not reachable: no use going on
                d.error = QString::fromUtf8(e.what());
                break;
            }
        return d;
    }, [=, this, number = device().number](const Done &d) {
        m_saving = false;
        if (!d.error.isEmpty())
            emit message(tr("Some changes couldn't be saved. %1").arg(d.error));
        else if (!d.lost.isEmpty())
            emit message(tr("The device rejected these changes: %1").arg(d.lost.join(QStringLiteral(", "))));
        else
            emit message(tr("Saved"));
        load(); // show what the device has now
        if (d.error.isEmpty()) {
            if (!name.isEmpty() && !d.lost.contains(tr("Camera name")))
                emit renamed(m_what, name);
            if (pictures)
                emit picturesChanged();
            if (labels)
                emit labelsChanged();
            if (clock)
                emit clockChanged(number);
        }
    }, [this](const QString &e) {
        m_saving = false;
        updateBar();
        emit message(e);
    });
}
