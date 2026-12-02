# `!CoreMath!` Module — Cryptography & Quantum Simulation (v5.0)

The `!CoreMath!` module provides high-precision math, cryptographic primitives, and a quantum gate circuit simulator for GrassGreen. It is completely isolated from host platform dependencies via the Platform Abstraction Layer (PAL) and runs on Windows, Linux, and Bare-Metal.

---

## 1. Cryptography & Precision Arithmetic

### `sha256(str)`
Computes the SHA-256 cryptographic digest of `str`, returning a 64-character lowercase hexadecimal string.

```grass
int main() {
    take password = "my_secure_password";
    take hash = sha256(password);
    gout << "SHA-256: " << hash << endl;
    return 0;
}
```

### `pow_mod(base, exp, mod)`
Performs fast modular exponentiation `(base ^ exp) % mod` with overflow protection (128-bit intermediate arithmetic).

```grass
int main() {
    take result = pow_mod(7, 560, 561);
    gout << "pow_mod result: " << result << endl;
    return 0;
}
```

### `crypto_rand(byte_count)`
Generates cryptographically secure random bytes (an array of values `0..255`):
- **Windows:** `CryptGenRandom` / `CryptAcquireContext` (CryptoAPI).
- **Linux:** direct read from `/dev/urandom`.
- **Bare-Metal:** hardware `RDRAND` (x86-64) or `RDTSC` entropy mixing.

### `gcd(a, b)`
Computes the greatest common divisor using Euclid's algorithm.

### `pow_e(base, exp)`
Computes high-precision floating-point exponentiation without overflow.

### `pi()`
Returns Pi with high precision (up to 40 decimal digits).

---

## 2. Quantum Circuit Simulator

Simulates quantum registers with complex state amplitudes `|0>` and `|1>`, supporting superposition, phase flips, and entanglement:

- `qb_init(name)` — initializes a qubit to `|0>`.
- `h(name)` — Hadamard gate (places the qubit into equal superposition `(|0> + |1>) / sqrt(2)`).
- `x(name)` — Pauli-X gate (quantum NOT).
- `z(name)` — Pauli-Z gate (180° phase flip).
- `cnot(control, target)` — Controlled-NOT gate (entangles two qubits).
- `q_measure(name)` — collapses the wavefunction according to Born's rule and returns `0` or `1`.
- `q_rand(name)` — measures a qubit in superposition to return a random bit.

---

## Complete Example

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
