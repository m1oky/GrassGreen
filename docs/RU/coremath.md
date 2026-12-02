# Модуль `!CoreMath!` — Криптография и квантовые вычисления (v5.0)

Модуль `!CoreMath!` предоставляет высокоточные математические алгоритмы, функции криптографической защиты данных и симулятор квантовых вентилей для языка GrassGreen. Модуль полностью изолирован от платформенных зависимостей через PAL (Platform Abstraction Layer) и функционирует на Windows, Linux и Bare-Metal.

---

## 1. Криптография и точная арифметика

### `sha256(str)`
Вычисляет криптографический хэш SHA-256 для входной строки. Возвращает строку из 64 шестнадцатеричных символов в нижнем регистре.

```grass
int main() {
    take password = "my_secure_password";
    take hash = sha256(password);
    gout << "SHA-256: " << hash << endl;
    return 0;
}
```

### `pow_mod(base, exp, mod)`
Выполняет быстрое модулярное возведение в степень `(base ^ exp) % mod` с защитой от переполнения (128-битная промежуточная арифметика).

```grass
int main() {
    take result = pow_mod(7, 560, 561);
    gout << "pow_mod result: " << result << endl;
    return 0;
}
```

### `crypto_rand(byte_count)`
Генерирует криптографически стойкие случайные байты (массив значений `0..255`).
- **Windows:** `CryptGenRandom` / `CryptAcquireContext` (CryptoAPI).
- **Linux:** прямое чтение из `/dev/urandom`.
- **Bare-Metal:** аппаратный генератор энтропии `RDRAND` (x86-64) или смесь счётчиков `RDTSC`.

### `gcd(a, b)`
Находит наибольший общий делитель двух целых чисел по алгоритму Евклида.

### `pow_e(base, exp)`
Вычисляет точную степень числа с плавающей точкой без переполнения.

### `pi()`
Возвращает константу Pi с повышенной точностью (до 40 знаков после запятой).

---

## 2. Квантовый симулятор (Quantum Circuit)

Модуль моделирует квантовые регистры с комплексными амплитудами состояний `|0>` и `|1>`, поддерживая суперпозицию, фазовые сдвиги и квантовую запутанность:

- `qb_init(name)` — инициализирует кубит в базовое состояние `|0>`.
- `h(name)` — вентиль Адамара (переводит кубит в суперпозицию `(|0> + |1>) / sqrt(2)`).
- `x(name)` — вентиль Паули-X (квантовое NOT).
- `z(name)` — вентиль Паули-Z (фазовый сдвиг на 180°).
- `cnot(control, target)` — управляемый вентиль CNOT (запутывание двух кубитов).
- `q_measure(name)` — измерение кубита с коллапсом волновой функции (возвращает `0` или `1`).
- `q_rand(name)` — возвращает случайный бит на основе измерения кубита в суперпозиции.

---

## Полный пример квантово-криптографического генератора

```grass
!GrassGreen!
!CoreMath!

int main() {
    gout << "=== GrassGreen CoreMath Demo ===" << endl;

    take pub_key = pow_mod(2, 15, 29);
    gout << "Diffie-Hellman Public Key: " << pub_key << endl;

    take digest = sha256("GrassGreen-CoreMath-Payload");
    gout << "SHA-256 Digest: " << digest << endl;

    qb_init("alice");
    qb_init("bob");
    h("alice");
    cnot("alice", "bob");

    take bit_alice = q_measure("alice");
    gout << "Measured Alice Qubit: " << bit_alice << endl;
    return 0;
}
```
