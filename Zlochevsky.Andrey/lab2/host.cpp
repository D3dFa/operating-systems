#include "connection.hpp"
#include "game.hpp"

#include <QApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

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
class GameWindow final : public QWidget {
public:
    GameWindow(Session& session, bool selfTest) : session_(session), selfTest_(selfTest) {
        setWindowTitle(QStringLiteral("Волк и семеро козлят"));
        resize(620, 420);
        auto* layout = new QVBoxLayout(this);
        auto* prompt = new QLabel(QStringLiteral("Число волка от 1 до 100"), this);
        auto* status = new QLabel(QStringLiteral("Запуск хоста. Ожидаем подключения козлёнка."), this);
        status_ = status;
        number_ = new QSpinBox(this);
        number_->setRange(1, 100);
        number_->setValue(50);
        submit_ = new QPushButton(QStringLiteral("Сделать ход"), this);
        log_ = new QPlainTextEdit(this);
        log_->setReadOnly(true);
        layout->addWidget(status);
        layout->addWidget(prompt);
        layout->addWidget(number_);
        layout->addWidget(submit_);
        layout->addWidget(log_);

        enableInput(false);
        choiceTimer_.setSingleShot(true);
        choiceTimer_.setTimerType(Qt::PreciseTimer);
        connect(&choiceTimer_, &QTimer::timeout, this, [this] {
            launchRound(std::uniform_int_distribution<int>(1, 100)(random_), true);
        });
        connect(submit_, &QPushButton::clicked, this, [this] { launchRound(number_->value(), false); });
        connect(&pollTimer_, &QTimer::timeout, this, [this] { poll(); });
        pollTimer_.start(15);

        pending_ = std::async(std::launch::async, [&session] {
            session.receiveHello();
            return 0;
        });
    }

private:
    enum class Stage { Connecting, Choosing, Rolling, Finishing, Done };
    static constexpr std::array<int, 5> testNumbers_ {1, 100, 25, 100, 100};
    static constexpr std::array<int, 5> testKid_ {1, 1, 25, 1, 25};
    static constexpr std::array<bool, 5> testAlive_ {true, false, true, false, false};

    Session& session_;
    bool selfTest_;
    Stage stage_ = Stage::Connecting;
    QLabel* status_ = nullptr;
    QSpinBox* number_ = nullptr;
    QPushButton* submit_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QTimer choiceTimer_;
    QTimer pollTimer_;
    std::future<int> pending_;
    std::mt19937 random_{std::random_device{}()};
    int round_ = 0;
    int wolf_ = 0;
    int deadRounds_ = 0;
    bool alive_ = true;
    bool automatic_ = false;

    void enableInput(bool enabled) {
        number_->setEnabled(enabled);
        submit_->setEnabled(enabled);
    }

    void beginChoice() {
        stage_ = Stage::Choosing;
        status_->setText(QStringLiteral("Ваш ход. Через 3 секунды число будет выбрано автоматически."));
        enableInput(true);
        choiceTimer_.start(3000);
        if (selfTest_) {
            number_->setValue(testNumbers_.at(static_cast<std::size_t>(round_)));
            QTimer::singleShot(0, submit_, &QPushButton::click);
        }
    }

    void launchRound(int wolf, bool automatic) {
        if (stage_ != Stage::Choosing) return;
        try {
            choiceTimer_.stop();
            enableInput(false);
            stage_ = Stage::Rolling;
            wolf_ = wolf;
            automatic_ = automatic;
            status_->setText(QStringLiteral("Ожидаем число козлёнка."));
            pending_ = std::async(std::launch::async, [this] { return session_.roll(); });
        } catch (const std::exception& error) {
            failGame(error);
        }
    }

    void applyRound(int kid) {
        if (kid < 1 || kid > (alive_ ? 100 : 50)) {
            throw std::runtime_error("client roll out of range");
        }
        const auto result = resolveRound(wolf_, kid, alive_);
        session_.setAlive(result.alive);
        alive_ = result.alive;
        deadRounds_ = alive_ ? 0 : deadRounds_ + 1;

        log_->appendPlainText(QStringLiteral(
            "Ход %1. Волк: %2%3, козлёнок: %4. Спряталось: %5, поймано: %6, мёртвых: %7, воскресло: %8.")
            .arg(round_ + 1).arg(wolf_).arg(automatic_ ? QStringLiteral(" (случайно)") : QString())
            .arg(kid).arg(int(result.hidden)).arg(int(result.caught))
            .arg(int(!result.alive)).arg(int(result.revived)));

        if (selfTest_) {
            const auto index = static_cast<std::size_t>(round_);
            if (kid != testKid_.at(index) || alive_ != testAlive_.at(index) ||
                (deadRounds_ >= 2) != (index + 1 == testNumbers_.size())) {
                throw std::runtime_error("unexpected game progression");
            }
        }

        ++round_;
        if (deadRounds_ == 2) {
            stage_ = Stage::Finishing;
            status_->setText(QStringLiteral("Два хода подряд все козлята мертвы. Завершаем игру."));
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
                log_->appendPlainText(QStringLiteral("Козлёнок подключился."));
                beginChoice();
            } else if (stage_ == Stage::Rolling) {
                applyRound(response);
            } else if (stage_ == Stage::Finishing) {
                stage_ = Stage::Done;
                pollTimer_.stop();
                status_->setText(QStringLiteral("Игра завершена. Козлёнок отключился."));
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
        choiceTimer_.stop();
        pollTimer_.stop();
        enableInput(false);
        status_->setText(QStringLiteral("Связь с козлёнком завершена с ошибкой."));
        log_->appendPlainText(QString::fromUtf8(error.what()));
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
        GameWindow window(session, selfTest);
        if (!selfTest) window.show();
        return application.exec();
    } catch (const std::exception& error) {
        std::cerr << "host: " << error.what() << '\n';
        return 1;
    }
}
