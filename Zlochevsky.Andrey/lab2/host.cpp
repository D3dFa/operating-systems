#include "connection.hpp"
#include "game.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <exception>
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>

namespace {
constexpr int choiceTimeMs = 3000;

constexpr auto stylesheet = R"(
    QWidget { color: #e8eee8; }
    QWidget#game { background: #17211e; }
    QLabel#title { font-size: 30px; font-weight: bold; color: #f3f6f1; }
    QLabel#heading { font-size: 18px; font-weight: bold; }
    QLabel#caption { color: #b6c8bf; }
    QLabel#metric { font-size: 24px; font-weight: bold; color: #f3f6f1; }
    QFrame#panel { background: #22312c; border: 1px solid #41564c; border-radius: 9px; }
    QPushButton, QSpinBox {
        background: #293c33; border: 1px solid #587367; border-radius: 5px;
        min-height: 34px; padding: 1px 12px;
    }
    QPushButton:hover { background: #365044; }
    QPushButton:pressed { background: #172b22; }
    QPushButton:focus, QSpinBox:focus { border: 1px solid #c9e78f; }
    QPushButton#primary {
        background: #c9e78f; border-color: #c9e78f; color: #182312; font-weight: bold;
    }
    QPushButton#primary:hover { background: #def4b0; }
    QPushButton#primary:pressed { background: #aed870; }
    QPushButton#primary:disabled, QPushButton:disabled, QSpinBox:disabled {
        background: #263630; border-color: #41564c; color: #a4b5ac;
    }
    QProgressBar { background: #17211e; border: 0; border-radius: 3px; }
    QProgressBar::chunk { background: #c9e78f; border-radius: 3px; }
    QTableWidget {
        background: #22312c; alternate-background-color: #273832;
        border: 1px solid #41564c; border-radius: 7px;
    }
    QHeaderView::section {
        background: #293c33; color: #d7e5dc; padding: 6px 10px;
        border: 0; border-bottom: 1px solid #41564c; font-weight: bold;
    }
)";

QLabel* label(const QString& text, const char* role = nullptr) {
    auto* widget = new QLabel(text);
    widget->setTextFormat(Qt::PlainText);
    if (role) widget->setObjectName(QLatin1String(role));
    return widget;
}

QFrame* panel() {
    auto* widget = new QFrame;
    widget->setObjectName(QStringLiteral("panel"));
    return widget;
}

QString outcome(const Round& round) {
    if (round.hidden) return QStringLiteral("Козлёнок спрятался");
    if (round.caught) return QStringLiteral("Волк поймал козлёнка");
    if (round.revived) return QStringLiteral("Козлёнок воскрес");
    return QStringLiteral("Козлёнок остался мёртвым");
}

class GameWindow final : public QWidget {
public:
    GameWindow(Session& session, bool selfTest) : session_(session), selfTest_(selfTest) {
        setWindowTitle(QStringLiteral("Волк и семеро козлят"));
        setObjectName(QStringLiteral("game"));
        setStyleSheet(QLatin1String(stylesheet));
        resize(900, 690);
        setMinimumWidth(750);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(22, 18, 22, 18);
        layout->setSpacing(12);
        layout->addLayout(makeHeader());
        layout->addWidget(makeControls());
        layout->addLayout(makeScoreboard());
        layout->addWidget(makeLastRound());
        layout->addWidget(label(QStringLiteral("История ходов"), "heading"));
        layout->addWidget(makeHistory(), 1);

        enableInput(false);
        choiceTimer_.setSingleShot(true);
        choiceTimer_.setTimerType(Qt::PreciseTimer);
        connect(&choiceTimer_, &QTimer::timeout, this, [this] {
            const int wolf = selfTest_ ? testNumbers_.front() :
                std::uniform_int_distribution<int>(1, 100)(random_);
            launchRound(wolf, true);
        });
        timerRefresh_.setInterval(40);
        connect(&timerRefresh_, &QTimer::timeout, this, [this] { updateCountdown(); });
        connect(&pollTimer_, &QTimer::timeout, this, [this] { poll(); });
        pollTimer_.start(15);

        pending_ = std::async(std::launch::async, [&session] {
            session.receiveHello();
            return 0;
        });
    }

private:
    enum class Stage { Connecting, Ready, Choosing, Rolling, Finishing, Done };
    static constexpr std::array<int, 5> testNumbers_ {1, 100, 25, 100, 100};
    static constexpr std::array<int, 5> testKid_ {1, 1, 25, 1, 25};
    static constexpr std::array<bool, 5> testAlive_ {true, false, true, false, false};

    Session& session_;
    bool selfTest_;
    Stage stage_ = Stage::Connecting;
    QLabel* status_ = nullptr;
    QLabel* clock_ = nullptr;
    QProgressBar* timeBar_ = nullptr;
    QStackedWidget* actionPages_ = nullptr;
    QLabel* intro_ = nullptr;
    QPushButton* start_ = nullptr;
    QWidget* inputPage_ = nullptr;
    QSpinBox* number_ = nullptr;
    QPushButton* submit_ = nullptr;
    QLabel* wolfScore_ = nullptr;
    QLabel* kidScore_ = nullptr;
    QLabel* kidState_ = nullptr;
    QLabel* streak_ = nullptr;
    QLabel* result_ = nullptr;
    QLabel* explanation_ = nullptr;
    QTableWidget* history_ = nullptr;
    QTimer choiceTimer_;
    QTimer timerRefresh_;
    QTimer pollTimer_;
    std::future<int> pending_;
    std::mt19937 random_{std::random_device{}()};
    int round_ = 0;
    int wolf_ = 0;
    int deadRounds_ = 0;
    bool alive_ = true;
    bool automatic_ = false;

    QLayout* makeHeader() {
        auto* row = new QHBoxLayout;
        auto* titles = new QVBoxLayout;
        titles->setSpacing(3);
        titles->addWidget(label(QStringLiteral("Волк и семеро козлят"), "title"));
        auto* goal = label(QStringLiteral(
            "Вы играете за волка. Поймайте козлёнка и не дайте ему воскреснуть на следующем ходу."),
            "caption");
        goal->setWordWrap(true);
        titles->addWidget(goal);
        row->addLayout(titles, 1);

        auto* exit = new QPushButton(QStringLiteral("Выйти"));
        connect(exit, &QPushButton::clicked, this, &QWidget::close);
        row->addWidget(exit, 0, Qt::AlignTop);
        return row;
    }

    QWidget* makeControls() {
        auto* container = panel();
        auto* layout = new QVBoxLayout(container);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(8);
        auto* top = new QHBoxLayout;
        status_ = label(QStringLiteral("Подключаем козлёнка…"), "heading");
        top->addWidget(status_, 1);
        top->addWidget(label(QStringLiteral("До автохода"), "caption"));
        clock_ = label(QStringLiteral("—"));
        clock_->setMinimumWidth(66);
        clock_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        top->addWidget(clock_);
        layout->addLayout(top);
        timeBar_ = new QProgressBar;
        timeBar_->setRange(0, choiceTimeMs);
        timeBar_->setValue(0);
        timeBar_->setTextVisible(false);
        timeBar_->setFixedHeight(6);
        layout->addWidget(timeBar_);

        actionPages_ = new QStackedWidget;
        auto* welcomePage = new QWidget;
        auto* welcome = new QHBoxLayout(welcomePage);
        welcome->setContentsMargins(0, 3, 0, 0);
        intro_ = label(QStringLiteral(
            "У вас будет 3 секунды на ход. Если время выйдет, волк выберет случайное число."),
            "caption");
        intro_->setWordWrap(true);
        start_ = new QPushButton(QStringLiteral("Начать игру"));
        start_->setObjectName(QStringLiteral("primary"));
        start_->setEnabled(false);
        connect(start_, &QPushButton::clicked, this, [this] {
            if (stage_ != Stage::Ready) return;
            actionPages_->setCurrentWidget(inputPage_);
            beginChoice();
        });
        welcome->addWidget(intro_, 1);
        welcome->addWidget(start_);

        inputPage_ = new QWidget;
        auto* input = new QHBoxLayout(inputPage_);
        input->setContentsMargins(0, 3, 0, 0);
        input->setSpacing(8);
        auto* range = label(QStringLiteral("Число 1–100"));
        number_ = new QSpinBox;
        number_->setRange(1, 100);
        number_->setValue(50);
        number_->setMinimumWidth(86);
        range->setBuddy(number_);
        submit_ = new QPushButton(QStringLiteral("Сделать ход"));
        submit_->setObjectName(QStringLiteral("primary"));
        connect(submit_, &QPushButton::clicked, this, [this] {
            number_->interpretText();
            launchRound(number_->value(), false);
        });
        input->addWidget(range);
        input->addWidget(number_);
        input->addWidget(submit_);
        input->addStretch();
        input->addWidget(label(QStringLiteral("Быстрый ход"), "caption"));
        for (const int value : {1, 50, 100}) {
            auto* quick = new QPushButton(QString::number(value));
            quick->setToolTip(QStringLiteral("Сразу сыграть число %1").arg(value));
            connect(quick, &QPushButton::clicked, this, [this, value] {
                number_->setValue(value);
                launchRound(value, false);
            });
            input->addWidget(quick);
        }
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
            auto* shortcut = new QShortcut(QKeySequence(key), inputPage_);
            shortcut->setContext(Qt::WidgetWithChildrenShortcut);
            connect(shortcut, &QShortcut::activated, submit_, &QPushButton::click);
        }

        actionPages_->addWidget(welcomePage);
        actionPages_->addWidget(inputPage_);
        layout->addWidget(actionPages_);
        return container;
    }

    QLayout* makeScoreboard() {
        auto* row = new QHBoxLayout;
        const auto addCard = [row](const QString& name, const QString& value, QLabel*& score) {
            auto* card = panel();
            auto* box = new QVBoxLayout(card);
            box->setContentsMargins(14, 9, 14, 9);
            box->setSpacing(4);
            box->addWidget(label(name, "caption"));
            score = label(value, "metric");
            box->addWidget(score);
            row->addWidget(card, 1);
        };
        addCard(QStringLiteral("Число волка"), QStringLiteral("—"), wolfScore_);
        addCard(QStringLiteral("Число козлёнка"), QStringLiteral("—"), kidScore_);
        addCard(QStringLiteral("Козлёнок"), QStringLiteral("Жив"), kidState_);
        addCard(QStringLiteral("Мёртвых ходов подряд"), QStringLiteral("0 / 2"), streak_);
        return row;
    }

    QWidget* makeLastRound() {
        auto* container = panel();
        auto* box = new QVBoxLayout(container);
        box->setContentsMargins(14, 9, 14, 10);
        box->setSpacing(4);
        result_ = label(QStringLiteral("Здесь будет итог хода"), "heading");
        explanation_ = label(QStringLiteral(
            "Если козлёнок жив, он прячется при разнице до 70. Если пойман, воскресает при разнице до 20."),
            "caption");
        explanation_->setWordWrap(true);
        explanation_->setMinimumHeight(explanation_->fontMetrics().lineSpacing() * 2);
        box->addWidget(result_);
        box->addWidget(explanation_);
        return container;
    }

    QWidget* makeHistory() {
        history_ = new QTableWidget(0, 5);
        history_->setHorizontalHeaderLabels({
            QStringLiteral("Ход"), QStringLiteral("Волк"), QStringLiteral("Козлёнок"),
            QStringLiteral("Разница"), QStringLiteral("Итог")
        });
        auto* header = history_->horizontalHeader();
        header->setSectionResizeMode(QHeaderView::ResizeToContents);
        header->setStretchLastSection(true);
        history_->verticalHeader()->hide();
        history_->verticalHeader()->setDefaultSectionSize(28);
        history_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        history_->setSelectionMode(QAbstractItemView::NoSelection);
        history_->setAlternatingRowColors(true);
        history_->setShowGrid(false);
        history_->setMinimumHeight(114);
        return history_;
    }

    void enableInput(bool enabled) {
        inputPage_->setEnabled(enabled);
    }

    void updateCountdown() {
        const int remaining = std::max(0, choiceTimer_.remainingTime());
        timeBar_->setValue(remaining);
        const auto seconds = QLocale(QLocale::Russian).toString(remaining / 1000.0, 'f', 1);
        clock_->setText(QStringLiteral("%1 с").arg(seconds));
    }

    void stopCountdown() {
        choiceTimer_.stop();
        timerRefresh_.stop();
        timeBar_->setValue(0);
        clock_->setText(QStringLiteral("—"));
    }

    void beginChoice() {
        stage_ = Stage::Choosing;
        status_->setText(QStringLiteral("Ход %1. Выберите число").arg(round_ + 1));
        enableInput(true);
        number_->setFocus(Qt::OtherFocusReason);
        number_->selectAll();
        choiceTimer_.start(choiceTimeMs);
        updateCountdown();
        timerRefresh_.start();
        if (selfTest_ && round_ != 0) {
            number_->setValue(testNumbers_.at(static_cast<std::size_t>(round_)));
            QTimer::singleShot(0, submit_, &QPushButton::click);
        }
    }

    void launchRound(int wolf, bool automatic) {
        if (stage_ != Stage::Choosing) return;
        try {
            stopCountdown();
            enableInput(false);
            stage_ = Stage::Rolling;
            wolf_ = wolf;
            automatic_ = automatic;
            status_->setText(QStringLiteral("Волк бросил %1. Ждём число козлёнка…").arg(wolf_));
            pending_ = std::async(std::launch::async, [this] { return session_.roll(); });
        } catch (const std::exception& error) {
            failGame(error);
        }
    }

    void showRound(int kid, const Round& result, bool wasAlive) {
        const int difference = std::abs(wolf_ - kid);
        const auto event = outcome(result);
        wolfScore_->setText(QString::number(wolf_));
        kidScore_->setText(QString::number(kid));
        kidState_->setText(alive_ ? QStringLiteral("Жив") : QStringLiteral("Мёртв"));
        kidState_->setStyleSheet(alive_ ? QStringLiteral("color: #c9e78f") :
            QStringLiteral("color: #ffc2a3"));
        streak_->setText(QStringLiteral("%1 / 2").arg(deadRounds_));
        result_->setText(QStringLiteral("Ход %1. %2").arg(round_ + 1).arg(event));

        const auto rule = wasAlive ? QStringLiteral("для укрытия нужно не больше 70") :
            QStringLiteral("для воскрешения нужно не больше 20");
        const auto counts = QStringLiteral("Спрятались %1  ·  Пойманы %2  ·  Мертвы %3")
            .arg(int(result.hidden)).arg(int(result.caught)).arg(int(!result.alive));
        const auto autoMove = automatic_ ? QStringLiteral(" Волк сыграл автоматически.") : QString();
        explanation_->setText(QStringLiteral("Разница %1, %2.%3\n%4")
            .arg(difference).arg(rule, autoMove, counts));

        const int row = history_->rowCount();
        history_->insertRow(row);
        const std::array<QString, 5> cells {
            QString::number(round_ + 1), QString::number(wolf_), QString::number(kid),
            QString::number(difference), event
        };
        for (int column = 0; column < static_cast<int>(cells.size()); ++column) {
            auto* cell = new QTableWidgetItem(cells.at(static_cast<std::size_t>(column)));
            if (column < 4) cell->setTextAlignment(Qt::AlignCenter);
            if (column == 1 && automatic_) cell->setToolTip(QStringLiteral("Автоматический ход волка"));
            if (column == 4) cell->setToolTip(counts);
            history_->setItem(row, column, cell);
        }
        history_->scrollToBottom();
    }

    void applyRound(int kid) {
        const bool wasAlive = alive_;
        if (kid < 1 || kid > (wasAlive ? 100 : 50)) {
            throw std::runtime_error("client roll out of range");
        }
        const auto result = resolveRound(wolf_, kid, wasAlive);
        session_.setAlive(result.alive);
        alive_ = result.alive;
        deadRounds_ = alive_ ? 0 : deadRounds_ + 1;
        showRound(kid, result, wasAlive);

        if (selfTest_) {
            const auto index = static_cast<std::size_t>(round_);
            if (kid != testKid_.at(index) || alive_ != testAlive_.at(index) ||
                automatic_ != (round_ == 0) || history_->rowCount() != round_ + 1 ||
                timeBar_->value() != 0 ||
                (deadRounds_ >= 2) != (index + 1 == testNumbers_.size())) {
                throw std::runtime_error("unexpected game progression");
            }
        }

        ++round_;
        if (deadRounds_ == 2) {
            stage_ = Stage::Finishing;
            status_->setText(QStringLiteral("Два мёртвых хода подряд. Завершаем игру…"));
            pending_ = std::async(std::launch::async, [this] {
                session_.finish();
                return 0;
            });
        } else {
            beginChoice();
        }
    }

    void poll() {
        using namespace std::chrono_literals;
        if (!pending_.valid() || pending_.wait_for(0ms) != std::future_status::ready) return;
        try {
            const int response = pending_.get();
            if (stage_ == Stage::Connecting) {
                stage_ = Stage::Ready;
                status_->setText(QStringLiteral("Козлёнок подключился"));
                start_->setEnabled(true);
                if (selfTest_) QTimer::singleShot(5300, Qt::PreciseTimer, start_, &QPushButton::click);
            } else if (stage_ == Stage::Rolling) {
                applyRound(response);
            } else if (stage_ == Stage::Finishing) {
                stage_ = Stage::Done;
                pollTimer_.stop();
                status_->setText(QStringLiteral("Волк победил!"));
                intro_->setText(QStringLiteral("Козлёнок остался мёртвым два хода подряд и отключился."));
                start_->hide();
                actionPages_->setCurrentIndex(0);
                if (selfTest_) {
                    std::cout << "lab2 OK, " << round_ << " rounds\n";
                    QApplication::exit(0);
                }
            }
        } catch (const std::exception& error) {
            failGame(error);
        }
    }

    void failGame(const std::exception& error) {
        stage_ = Stage::Done;
        stopCountdown();
        pollTimer_.stop();
        enableInput(false);
        start_->setEnabled(false);
        status_->setText(QStringLiteral("Связь с козлёнком прервалась"));
        result_->setText(QStringLiteral("Игра остановлена"));
        explanation_->setText(QString::fromUtf8(error.what()));
        std::cerr << "host: " << error.what() << '\n';
        if (selfTest_) QApplication::exit(1);
    }
};
}

int main(int argc, char** argv) {
    const bool selfTest = argc == 2 && std::string_view(argv[1]) == "--self-test";
    if (argc != 1 && !selfTest) {
        std::cerr << "usage: host_TYPE [--self-test]\n";
        return 2;
    }

    // Create the child before Qt creates threads or opens a display connection.
    std::signal(SIGPIPE, SIG_IGN);
    try {
        Session session(selfTest);
        QApplication application(argc, argv);
        QApplication::setStyle(QStringLiteral("Fusion"));
        GameWindow window(session, selfTest);
        window.show();
        return application.exec();
    } catch (const std::exception& error) {
        std::cerr << "host: " << error.what() << '\n';
        return 1;
    }
}
