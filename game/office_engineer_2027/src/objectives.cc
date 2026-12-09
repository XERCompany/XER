#include "objectives.h"

#include "helper/string_utils.h"

namespace XER::Games::OfficeEngineer2027 {
namespace {

bool HasAny(std::string_view text, std::initializer_list<std::string_view> needles) {
    for (std::string_view needle : needles) {
        if (text.find(needle) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

std::string NormalizeCommand(std::string_view command) {
    return XER::Helper::String::ToLowerAscii(
        XER::Helper::String::TrimAsciiWhitespaceCopy(command));
}

}  // namespace

OfficeEngineerGame::OfficeEngineerGame()
    : objectives_{
          {ObjectiveId::FindLanCable,
           "Задание 1/3 — найти LAN-провод",
           "Связь на корабле «Тихое море» пропала. Нужен свободный LAN-кабель.",
           {"Осмотритесь командой 'осмотреться'.",
            "Из каюты идите в коридор: 'идти коридор'.",
            "Из коридора идите в серверную: 'идти серверная'.",
            "Откройте шкаф с запасными кабелями: 'открыть шкаф'.",
            "Возьмите кабель: 'взять провод'."}},
          {ObjectiveId::ConnectRouterToSwitch,
           "Задание 2/3 — подключить роутер к коммутатору",
           "LAN-кабель найден. Его нужно установить между роутером и коммутатором.",
           {"Вернитесь к стойке в серверной.",
            "Провод уже в инвентаре — ничего искать не нужно.",
            "Введите: 'подключить кабель'.",
            "Правильная схема: роутер WAN/LAN -> коммутатор uplink."}},
          {ObjectiveId::VerifyConnection,
           "Задание 3/3 — проверить соединение",
           "Кабель установлен. Проверьте сеть на компьютере или ноутбуке.",
           {"Идите в инженерный отсек: 'идти офис'.",
            "На столе стоит ноутбук инженера.",
            "Введите: 'проверить ноутбук'.",
            "Если линк поднялся, команда покажет ping до роутера."}},
          {ObjectiveId::Complete,
           "Обучение завершено",
           "Связь восстановлена. Корабль «Тихое море» снова в сети.",
           {}}} {
}

std::string OfficeEngineerGame::Intro() const {
    return "Office Engineer 2027\n"
           "Корабль: «Тихое море». Роль: инженер.\n"
           "Введите 'помощь' для списка команд и 'подсказка' для направления.\n\n" +
           CurrentObjectiveText();
}

std::string OfficeEngineerGame::CurrentObjectiveText() const {
    const ObjectiveStep& step = CurrentObjective();
    return step.title + "\n" + step.briefing;
}

std::string OfficeEngineerGame::Hint() {
    const ObjectiveStep& step = CurrentObjective();
    if (step.hints.empty()) {
        return "Все задания выполнены.";
    }
    const std::string hint = step.hints[state_.hintIndex % step.hints.size()];
    ++state_.hintIndex;
    return "Подсказка: " + hint;
}

std::string OfficeEngineerGame::Execute(std::string_view command) {
    const std::string cmd = NormalizeCommand(command);
    if (cmd.empty()) {
        return "Введите команду. 'помощь' покажет доступные действия.";
    }
    if (cmd == "помощь" || cmd == "help" || cmd == "?") {
        return Help();
    }
    if (cmd == "подсказка" || cmd == "hint") {
        return Hint();
    }
    if (cmd == "осмотреться" || cmd == "look" || cmd == "осм") {
        return Look();
    }
    if (XER::Helper::String::StartsWith(cmd, "идти ") ||
        XER::Helper::String::StartsWith(cmd, "go ")) {
        return GoTo(cmd);
    }
    return Interact(cmd);
}

bool OfficeEngineerGame::IsComplete() const {
    return CurrentObjective().id == ObjectiveId::Complete;
}

std::string OfficeEngineerGame::Look() const {
    if (state_.location == "crew_cabin") {
        return "Каюта инженера. Узкая койка, планшет с заданием и дверь в коридор. "
               "Планшет подсвечивает цель: найти LAN-провод.";
    }
    if (state_.location == "corridor") {
        return "Коридор корабля. Налево — серверная, прямо — инженерный отсек, "
               "назад — каюта. На стене схема аварийной сети.";
    }
    if (state_.location == "network_room") {
        std::string text = "Серверная. Роутер горит жёлтым, коммутатор активен, "
                           "между ними пустой uplink.";
        text += state_.lockerOpen ? " Шкаф открыт." : " Рядом закрытый шкаф с кабелями.";
        if (state_.lockerOpen && !state_.hasLanCable) {
            text += " Внутри виден синий LAN-провод.";
        }
        return text;
    }
    if (state_.location == "office") {
        return "Инженерный отсек. На столе ноутбук, рядом монитор сетевой диагностики. "
               "Индикаторы коммутатора видны через стеклянную перегородку.";
    }
    return "Неизвестное помещение.";
}

std::string OfficeEngineerGame::GoTo(std::string_view command) {
    const std::string cmd = NormalizeCommand(command);
    std::string destination;
    if (HasAny(cmd, {"кают", "cabin"})) {
        destination = "crew_cabin";
    } else if (HasAny(cmd, {"коридор", "corridor"})) {
        destination = "corridor";
    } else if (HasAny(cmd, {"сервер", "network", "server"})) {
        destination = "network_room";
    } else if (HasAny(cmd, {"офис", "отсек", "office"})) {
        destination = "office";
    } else {
        return "Куда идти? Доступно: каюта, коридор, серверная, офис.";
    }

    if (state_.location == "crew_cabin" && destination != "corridor" &&
        destination != "crew_cabin") {
        return "Сначала выйдите из каюты в коридор: 'идти коридор'.";
    }
    if ((state_.location == "network_room" || state_.location == "office") &&
        destination == "crew_cabin") {
        return "Сначала вернитесь в коридор: 'идти коридор'.";
    }

    state_.location = destination;
    return "Вы переместились. " + Look();
}

std::string OfficeEngineerGame::Interact(std::string_view command) {
    const std::string cmd = NormalizeCommand(command);
    const ObjectiveId current = CurrentObjective().id;

    if (HasAny(cmd, {"открыть шкаф", "open locker", "open cabinet"})) {
        if (state_.location != "network_room") {
            return "Шкаф с кабелями находится в серверной.";
        }
        state_.lockerOpen = true;
        return "Шкаф открыт. На средней полке лежит синий LAN-провод. "
               "Команда: 'взять провод'.";
    }

    if (HasAny(cmd, {"взять провод", "взять кабель", "take cable", "take lan"})) {
        if (current != ObjectiveId::FindLanCable) {
            return state_.hasLanCable ? "LAN-провод уже у вас."
                                      : "Сейчас кабель не нужен для текущего задания.";
        }
        if (state_.location != "network_room") {
            return "Провод нужно искать в серверной. Маршрут: коридор -> серверная.";
        }
        if (!state_.lockerOpen) {
            return "Провод не виден. Попробуйте: 'открыть шкаф'.";
        }
        state_.hasLanCable = true;
        AdvanceObjective();
        return "LAN-провод взят. Задание 1 выполнено.\n" + CurrentObjectiveText();
    }

    if (HasAny(cmd, {"подключить кабель", "подключить провод", "connect cable",
                     "connect router switch", "use cable"})) {
        if (current != ObjectiveId::ConnectRouterToSwitch) {
            return "Сейчас это действие не соответствует активному заданию. "
                   "Введите 'подсказка'.";
        }
        if (state_.location != "network_room") {
            return "Роутер и коммутатор стоят в серверной. Вернитесь туда.";
        }
        if (!state_.hasLanCable) {
            return "Нечего подключать: сначала найдите LAN-провод.";
        }
        state_.cableConnected = true;
        AdvanceObjective();
        return "Кабель подключен: роутер -> коммутатор. Индикатор uplink стал зелёным.\n" +
               CurrentObjectiveText();
    }

    if (HasAny(cmd, {"проверить ноутбук", "проверить компьютер", "check laptop",
                     "check pc", "ping router", "ping"})) {
        if (current != ObjectiveId::VerifyConnection) {
            return "Проверка сети будет следующим заданием. Введите 'подсказка'.";
        }
        if (state_.location != "office") {
            return "Ноутбук находится в инженерном отсеке. Команда: 'идти офис'.";
        }
        if (!state_.cableConnected) {
            return "Ноутбук показывает: сеть недоступна. Проверьте кабель между "
                   "роутером и коммутатором.";
        }
        state_.connectionVerified = true;
        AdvanceObjective();
        return "Ноутбук: линк 1 Gbps, DHCP получен, ping 192.168.10.1 — 1 мс.\n"
               "Задание 3 выполнено. Обучение завершено!";
    }

    if (HasAny(cmd, {"роутер", "router", "коммутатор", "switch"})) {
        return "Сетевое оборудование находится в серверной. Для соединения используйте "
               "команду 'подключить кабель'.";
    }

    return "Команда не распознана. Введите 'подсказка' — игра покажет следующий шаг.";
}

std::string OfficeEngineerGame::Help() const {
    return "Команды:\n"
           "  осмотреться — описание помещения\n"
           "  идти коридор / идти серверная / идти офис / идти каюта\n"
           "  открыть шкаф — открыть шкаф с кабелями\n"
           "  взять провод — взять LAN-кабель\n"
           "  подключить кабель — соединить роутер и коммутатор\n"
           "  проверить ноутбук — выполнить сетевую диагностику\n"
           "  подсказка — следующая подсказка по активному заданию";
}

void OfficeEngineerGame::AdvanceObjective() {
    if (state_.objectiveIndex + 1 < objectives_.size()) {
        ++state_.objectiveIndex;
        state_.hintIndex = 0;
    }
}

const ObjectiveStep& OfficeEngineerGame::CurrentObjective() const {
    return objectives_[state_.objectiveIndex];
}

}  // namespace XER::Games::OfficeEngineer2027
