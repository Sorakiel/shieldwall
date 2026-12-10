// Тесты новых юнитов и паттернов зоны "Армии и данные". Запуск из корня репозитория:
// cmake -S tests/ui -B build/ui-tests && cmake --build build/ui-tests && ctest --test-dir build/ui-tests
#include <algorithm>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include "ArmyFactory.h"
#include "BuffGiver.h"
#include "Healer.h"
#include "Mage.h"
#include "MilitaryAcademy.h"
#include "SaveService.h"
#include "UnitCatalog.h"
#include "UnitCreator.h"
#include "UnitDecorator.h"
#include "UnitFactory.h"

namespace {

int failures = 0;
void check(bool ok, const char* what, int line) {
    if (!ok) { ++failures; std::cerr << "FAIL (строка " << line << "): " << what << "\n"; }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

UnitCatalog loadDefault() { return UnitCatalog::loadFromFile("data/units.txt"); }

std::unique_ptr<Unit> make(const UnitCatalog& c, UnitKind kind, const std::string& name) {
    for (const UnitSpec& s : c.specs()) if (s.kind == kind) return UnitFactory::create(s, name);
    return nullptr;
}

void testCatalogHasNewTypes() {
    UnitCatalog c = loadDefault();
    CHECK(c.specs().size() == 6);
    auto fort = make(c, UnitKind::GulyayGorod, "Гуляй-город");
    CHECK(fort && fort->hp() == 850 && fort->maxHp() == 1000 && fort->meleeAttack() == 0);
    CHECK(!dynamic_cast<IClonable*>(fort.get()) && !dynamic_cast<IHealable*>(fort.get()));
    fort->takeDamage(10);
    auto copy = fort->clone();
    CHECK(copy->hp() == 844);
    copy->takeDamage(2000);
    CHECK(!copy->isAlive() && fort->hp() == 844);
    auto mage = make(c, UnitKind::Mage, "Мерлин");
    CHECK(mage && mage->kind() == UnitKind::Mage);
    CHECK(dynamic_cast<IClonable*>(mage.get()) == nullptr);   // маг не клонируется
    CHECK(dynamic_cast<IHealable*>(mage.get()) == nullptr);   // и не лечится
    auto healer = make(c, UnitKind::Healer, "Ада");
    CHECK(dynamic_cast<IHealable*>(healer.get()) != nullptr);
    CHECK(dynamic_cast<IClonable*>(healer.get()) == nullptr);
    auto light = make(c, UnitKind::Light, "Тиль");
    CHECK(dynamic_cast<IClonable*>(light.get()) && dynamic_cast<IHealable*>(light.get()));
    auto heavy = make(c, UnitKind::Heavy, "Гурм");
    CHECK(dynamic_cast<IClonable*>(heavy.get()) == nullptr && dynamic_cast<IHealable*>(heavy.get()));
}

void testBadNewSpecs() {
    auto err = [](const std::string& line) {
        std::istringstream in("version;1\n" + line + "\n");
        try { UnitCatalog::loadFromStream(in, "t.txt"); } catch (const DataError&) { return true; }
        return false;
    };
    CHECK(err("mage;14;2;0;3;0;25"));        // нулевая сила
    CHECK(err("mage;14;2;150;3;0;25"));      // шанс больше 100
    CHECK(err("healer;18;2;8;0;0;22"));      // нулевой радиус
    CHECK(err("light;20;7;5;0;1;10"));       // выстрел у лёгкого
}

void testCloneNumbers() {
    std::mt19937 rng(42);
    for (int team = 0; team < 2; ++team) {
        Army army;
        army.add(std::make_unique<Archer>("Дарр", 20, 2, 7, 3, 1, 18));
        army.at(0)->takeDamage(4);
        army.add(std::make_unique<Mage>("Маг", 20, 1, 100, 1, 0, 25));
        army.add(std::make_unique<Mage>("Второй маг", 20, 1, 100, 1, 0, 25));
        auto* mage = dynamic_cast<Mage*>(army.at(1));
        CHECK(mage->cast(army, 1, rng).cloneName == "Дарр [Клон 1]");
        CHECK(army.at(0)->name() == "Дарр" && army.at(1)->hp() == 16);
        CHECK(dynamic_cast<Archer*>(army.at(1)) != nullptr);
        // Единственная цель в радиусе — первая копия.
        CHECK(mage->cast(army, 2, rng).cloneName == "Дарр [Клон 2]");
        army.at(1)->takeDamage(100);
        army.at(2)->takeDamage(100);
        mage->takeDamage(100);
        army.removeDead();
        auto* otherMage = dynamic_cast<Mage*>(army.at(1));
        CHECK(otherMage->cast(army, 1, rng).cloneName == "Дарр [Клон 3]");
    }
}

void testWoundedClone() {
    const auto catalog = loadDefault();
    std::mt19937 rng(9);
    for (auto kind : {UnitKind::Light, UnitKind::Archer}) {
        Army army;
        army.add(make(catalog, kind, "Дарр"));
        army.add(make(catalog, kind, "Дарр"));
        army.add(std::make_unique<Mage>("Маг", 20, 1, 100, 1, 0, 25));
        Unit* wounded = army.at(1);
        wounded->takeDamage(wounded->maxHp() - 1);
        auto* mage = dynamic_cast<Mage*>(army.at(2));
        auto result = mage->cast(army, 2, rng);
        CHECK(result.success && result.sourceIndex == 1 && result.cloneHp == 1);
        CHECK(army.at(2)->hp() == 1 && army.at(2)->maxHp() == wounded->maxHp());
        result = mage->cast(army, 3, rng);
        CHECK(result.sourceIndex == 2 && result.cloneHp == 1 && army.at(3)->hp() == 1);
        dynamic_cast<IHealable*>(army.at(2))->heal(2);
        CHECK(wounded->hp() == 1 && army.at(2)->hp() == 3 && army.at(3)->hp() == 1);
    }
}

void testFormationAbilities() {
    Army army, enemy;
    const auto catalog = loadDefault();
    army.setFormation(Formation::Triple);
    enemy.add(make(catalog, UnitKind::Heavy, "Враг"));
    army.add(make(catalog, UnitKind::Light, "Передовой"));
    army.add(std::make_unique<Mage>("Маг", 20, 1, 100, 1, 0, 10));
    army.add(make(catalog, UnitKind::Heavy, "Справа"));
    army.add(make(catalog, UnitKind::Heavy, "Сзади"));
    std::mt19937 rng(1);
    BuffGiver giver(100);
    CHECK(!giver.tryGrant(army, 0, rng, &enemy).granted);
    CHECK(army.layout().distance(2, 3, army.size()) == 3);
    auto* mage = dynamic_cast<Mage*>(army.at(1));
    CHECK(mage->cast(army, 1, rng, &enemy).success); // сосед слева, напротив мага пусто
    army.at(0)->takeDamage(1000);
    army.removeDead();
    CHECK(army.facesEnemy(0, &enemy) && !army.facesEnemy(1, &enemy));
    army.setFormation(Formation::Wall);
    CHECK(army.layout().distance(0, 2, army.size()) == 2);
}

void testDamagePublisher() {
    struct Listener : DamageObserver {
        int hits = 0, deaths = 0, lastHp = -1;
        std::string name;
        void onDamage(const DamageNotice& hit) override {
            ++hits;
            deaths += hit.killed();
            lastHp = hit.hpAfter;
            name = hit.unit.name();
        }
    };
    auto listener = std::make_shared<Listener>();
    auto catalog = loadDefault();
    auto soldier = make(catalog, UnitKind::Heavy, "Страж");
    soldier->subscribe(listener);
    soldier = decorate(decorate(std::move(soldier), BuffKind::Helmet), BuffKind::Shield);
    soldier->subscribe(listener);
    soldier->takeDamage(1);
    CHECK(listener->hits == 1 && listener->name == soldier->name());
    soldier->clone()->takeDamage(1000);
    CHECK(listener->hits == 1);
    soldier->takeDamage(1000);
    CHECK(listener->deaths == 1 && listener->lastHp == 0);
    soldier->unsubscribe(listener);
    soldier->takeDamage(1);
    CHECK(listener->hits == 2);
    auto fort = make(catalog, UnitKind::GulyayGorod, "Щит");
    fort->subscribe(listener);
    fort->takeDamage(1);
    CHECK(listener->hits == 3 && listener->lastHp == 850);
    fort->takeDamage(10);
    CHECK(listener->hits == 4 && listener->lastHp == 844);
}

void testMage() {
    UnitCatalog c = loadDefault();
    std::mt19937 rng(7);
    Army a;
    a.add(make(c, UnitKind::Light, "Первый"));
    a.add(make(c, UnitKind::Mage, "Маг"));
    a.add(make(c, UnitKind::Heavy, "Тяжёлый"));
    Mage* mage = dynamic_cast<Mage*>(a.at(1));
    CHECK(mage && mage->power() == 10);

    // Единственный клонируемый - лёгкий; тяжёлый и сам маг не подходят
    int successes = 0;
    for (int i = 0; i < 40; ++i) {
        Army b;
        b.add(make(c, UnitKind::Light, "Первый"));
        b.add(make(c, UnitKind::Mage, "Маг"));
        b.add(make(c, UnitKind::Heavy, "Тяжёлый"));
        auto r = dynamic_cast<Mage*>(b.at(1))->cast(b, 1, rng);
        CHECK(r.performed && r.target == "Первый");
        if (r.success) {
            ++successes;
            CHECK(b.size() == 4);
            CHECK(b.at(1)->name() == "Первый [Клон 1]" && b.at(2)->kind() == UnitKind::Mage);   // копия перед магом
        } else {
            CHECK(b.size() == 3);
        }
    }
    CHECK(successes > 0 && successes < 40);

    // Первый ряд не колдует
    Army front;
    front.add(make(c, UnitKind::Mage, "Маг"));
    front.add(make(c, UnitKind::Light, "Л"));
    CHECK(!dynamic_cast<Mage*>(front.at(0))->cast(front, 0, rng).performed);
    CHECK(front.size() == 2);

    // Радиус: клонируемый вне радиуса недосягаем (радиус мага 3)
    Army far;
    far.add(make(c, UnitKind::Light, "Далёкий"));
    for (int i = 0; i < 4; ++i) far.add(make(c, UnitKind::Heavy, "Т"));
    far.add(make(c, UnitKind::Mage, "Маг"));
    CHECK(!dynamic_cast<Mage*>(far.at(5))->cast(far, 5, rng).performed);
}

void testHealer() {
    UnitCatalog c = loadDefault();
    std::mt19937 rng(3);
    Army a;
    a.add(make(c, UnitKind::Light, "Раненый"));
    a.add(make(c, UnitKind::Healer, "Ада"));
    a.add(make(c, UnitKind::Mage, "Маг"));
    a.at(0)->takeDamage(10);
    a.at(2)->takeDamage(5);   // маг ранен, но лечить его нельзя
    Healer* h = dynamic_cast<Healer*>(a.at(1));
    auto r = h->cast(a, 1, rng);
    CHECK(r.performed && r.target == "Раненый" && r.restored == 8);
    CHECK(a.at(0)->hp() == 18 && a.at(2)->hp() == 9);
    r = h->cast(a, 1, rng);
    CHECK(r.restored == 2 && a.at(0)->hp() == 20);          // не выше максимума
    r = h->cast(a, 1, rng);
    CHECK(!r.performed && a.at(2)->hp() == 9);              // остался только маг - никого не лечим

    Army front;
    front.add(make(c, UnitKind::Healer, "Ада"));
    front.add(make(c, UnitKind::Light, "Л"));
    front.at(1)->takeDamage(5);
    CHECK(!dynamic_cast<Healer*>(front.at(0))->cast(front, 0, rng).performed);
    CHECK(front.at(1)->hp() == 15);
}

void testDecorator() {
    UnitCatalog c = loadDefault();
    auto heavy = make(c, UnitKind::Heavy, "Гурм");
    auto helmeted = decorate(std::move(heavy), BuffKind::Helmet);
    CHECK(helmeted->defense() == 7 && helmeted->name() == "Гурм [шлем]");
    CHECK(helmeted->kind() == UnitKind::Heavy);
    auto spear = decorate(std::move(helmeted), BuffKind::Spear);   // обёртки складываются
    CHECK(spear->defense() == 7 && spear->meleeAttack() == 13);
    spear->takeDamage(5);
    CHECK(spear->hp() == 40);
    auto copy = spear->clone();
    CHECK(copy->hp() == 40 && copy->meleeAttack() == 13 && copy->name() == spear->name());
    copy->takeDamage(10);
    CHECK(spear->hp() == 40);   // копия независима
    dynamic_cast<IHealable*>(spear.get())->heal(100);
    CHECK(spear->hp() == 45);

    bool threw = false;
    try { decorate(make(c, UnitKind::Mage, "М"), BuffKind::Shield); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);   // мага нельзя лечить, значит и декорировать нельзя
}

void testBuffGiver() {
    UnitCatalog c = loadDefault();
    std::mt19937 rng(11);
    BuffGiver giver(100);   // шанс 100% - проверяем правило "один за ход"
    Army a;
    a.add(make(c, UnitKind::Heavy, "Т1"));
    a.add(make(c, UnitKind::Light, "Л1"));
    a.add(make(c, UnitKind::Heavy, "Т2"));
    a.add(make(c, UnitKind::Light, "Л2"));

    giver.newTurn();
    auto r1 = giver.tryGrant(a, 1, rng);
    CHECK(r1.granted && giver.usedThisTurn());
    auto r2 = giver.tryGrant(a, 3, rng);
    CHECK(!r2.granted);                     // второй бонус за тот же ход нельзя
    giver.newTurn();
    auto r3 = giver.tryGrant(a, 3, rng);
    CHECK(r3.granted && r3.receiver.rfind("Т2", 0) == 0);   // у Л2 единственный сосед-тяжёлый - Т2
    CHECK(a.at(0)->name().find('[') != std::string::npos || a.at(2)->name().find('[') != std::string::npos);
    CHECK(a.size() == 4);

    // Нет тяжёлого рядом - бонуса нет
    Army lone;
    lone.add(make(c, UnitKind::Light, "Л"));
    lone.add(make(c, UnitKind::Archer, "Лук"));
    giver.newTurn();
    CHECK(!giver.tryGrant(lone, 0, rng).granted);

    // Шанс 0 - бонуса нет
    BuffGiver never(0);
    CHECK(!never.tryGrant(a, 1, rng).granted);
}

void testBuffNotRepeated() {
    UnitCatalog c = loadDefault();
    auto heavy = decorate(make(c, UnitKind::Heavy, "Гурм"), BuffKind::Helmet);
    heavy = decorate(std::move(heavy), BuffKind::Spear);
    CHECK(hasBuff(*heavy, BuffKind::Helmet) && hasBuff(*heavy, BuffKind::Spear));
    CHECK(!hasBuff(*heavy, BuffKind::Shield) && !hasBuff(*heavy, BuffKind::Horse));
    CHECK(!hasBuff(*make(c, UnitKind::Heavy, "Голый"), BuffKind::Helmet));

    // Шанс 100%, один тяжёлый рядом с лёгким: за четыре хода выпадают все четыре разных бонуса
    for (unsigned seed = 0; seed < 50; ++seed) {
        std::mt19937 rng(seed);
        BuffGiver giver(100);
        Army a;
        a.add(make(c, UnitKind::Archer, "Передовой"));
        a.add(make(c, UnitKind::Light, "Л"));
        a.add(make(c, UnitKind::Heavy, "Т"));
        std::vector<int> seen;
        for (int turn = 0; turn < 4; ++turn) {
            giver.newTurn();
            auto r = giver.tryGrant(a, 1, rng);
            CHECK(r.granted);
            CHECK(std::find(seen.begin(), seen.end(), static_cast<int>(r.buff)) == seen.end());
            seen.push_back(static_cast<int>(r.buff));
        }
        CHECK(hasBuff(*a.at(2), BuffKind::Helmet) && hasBuff(*a.at(2), BuffKind::Shield) &&
              hasBuff(*a.at(2), BuffKind::Spear) && hasBuff(*a.at(2), BuffKind::Horse));
        const std::string name = a.at(2)->name();
        giver.newTurn();
        CHECK(!giver.tryGrant(a, 1, rng).granted);   // все бонусы выданы, больше давать нечего
        CHECK(a.at(2)->name() == name);
    }
}

void testFactoryMethodAndAcademy() {
    UnitCatalog c = loadDefault();
    CHECK(UnitCreator::forKind(UnitKind::Mage).kind() == UnitKind::Mage);
    MilitaryAcademy academy(c);
    CHECK(academy.available().size() == 6);
    CHECK(academy.offers(UnitKind::Healer) && academy.sample(UnitKind::Heavy)->maxHp() == 45);

    Army army;
    CHECK(academy.tryEnlist(army, UnitKind::Heavy, "А", 60));   // 30
    CHECK(academy.tryEnlist(army, UnitKind::Heavy, "Б", 60));   // 60
    CHECK(!academy.tryEnlist(army, UnitKind::Light, "В", 60));  // не помещается
    CHECK(army.size() == 2 && army.totalCost() == 60);
    auto u1 = academy.enlist(UnitKind::Archer, "Х");
    auto u2 = academy.enlist(UnitKind::Archer, "Х");
    CHECK(u1.get() != u2.get());   // каждый раз новый экземпляр, не образец

    // Академия только из части типов не продаёт чужих
    std::istringstream in("version;1\nlight;20;7;0;0;1;10\n");
    MilitaryAcademy small(UnitCatalog::loadFromStream(in, "t"));
    CHECK(!small.offers(UnitKind::Mage));
    CHECK(!small.tryEnlist(army, UnitKind::Mage, "М", 1000));
}

void testArmyFactories() {
    UnitCatalog c = loadDefault();
    for (ArmyAlgorithm algo : {ArmyAlgorithm::Compact, ArmyAlgorithm::Random}) {
        auto factory = makeArmyFactory(algo, c);
        for (int limit : {0, 9, 10, 100, 300}) {
            std::mt19937 rng(42);
            Army army = factory->createArmy(limit, rng);
            CHECK(army.totalCost() <= limit);
            CHECK(limit < 10 ? army.size() == 0 : army.size() > 0);
        }
    }
    // Сжатая фабрика: состав не зависит от seed, лимит выбирается плотно
    auto compact = makeArmyFactory(ArmyAlgorithm::Compact, c);
    std::mt19937 r1(1), r2(999);
    Army a = compact->createArmy(150, r1), b = compact->createArmy(150, r2);
    CHECK(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) CHECK(a.at(i)->kind() == b.at(i)->kind());
    CHECK(a.at(0)->kind() == UnitKind::GulyayGorod); // самый дорогой первым
    CHECK(150 - a.totalCost() < 10);                // остаток меньше самого дешёвого юнита
    // Случайная фабрика воспроизводима по seed
    auto random = makeArmyFactory(ArmyAlgorithm::Random, c);
    std::mt19937 s1(5), s2(5);
    Army x = random->createArmy(200, s1), y = random->createArmy(200, s2);
    CHECK(x.size() == y.size());
    for (std::size_t i = 0; i < x.size(); ++i)
        CHECK(x.at(i)->kind() == y.at(i)->kind() && x.at(i)->name() == y.at(i)->name());
}

void testSaveRoundTrip() {
    UnitCatalog c = loadDefault();
    auto factory = makeArmyFactory(ArmyAlgorithm::Compact, c);
    std::mt19937 rng(8);
    Army a = factory->createArmy(200, rng), b = factory->createArmy(200, rng);
    SaveData data;
    data.phase = SavePhase::Battle; data.costLimit = 200; data.seed = 77; data.turn = 0;
    data.armyA = SaveService::snapshot(a);
    data.armyB = SaveService::snapshot(b);
    std::ostringstream out;
    SaveService::write(data, out);
    std::istringstream in(out.str());
    SaveData back = SaveService::read(in, "mem");
    CHECK(back.armyA.size() == a.size());
    bool same = true;
    for (std::size_t i = 0; i < back.armyA.size(); ++i) {
        const UnitSpec& s = back.armyA[i].spec;
        auto rebuilt = UnitFactory::create(s, back.armyA[i].name);
        const Unit* orig = a.at(i);
        same = same && rebuilt->kind() == orig->kind() && rebuilt->maxHp() == orig->maxHp() &&
               rebuilt->defense() == orig->defense() && rebuilt->meleeAttack() == orig->meleeAttack();
    }
    CHECK(same);
}

}  // namespace

int main() {
    testCatalogHasNewTypes();
    testBadNewSpecs();
    testDamagePublisher();
    testMage();
    testFormationAbilities();
    testCloneNumbers();
    testWoundedClone();
    testHealer();
    testDecorator();
    testBuffGiver();
    testBuffNotRepeated();
    testFactoryMethodAndAcademy();
    testArmyFactories();
    testSaveRoundTrip();
    if (failures == 0) { std::cout << "pattern tests: OK\n"; return 0; }
    std::cerr << failures << " проверок не прошло\n";
    return 1;
}
