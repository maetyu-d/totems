"""Independent derivation of the two RANDOM_REF constants in tests/CMakeLists.txt."""
import hashlib, struct, uuid
u = uuid.UUID("00112233-4455-6677-8899-aabbccddeeff").bytes
for seed, tick, k in ((0, 0, 0), (2**64 - 1, 12345, 7)):
    d = hashlib.sha256(struct.pack(">Q", seed) + u + struct.pack(">QI", tick, k)).digest()
    print(repr((int.from_bytes(d[:8], "big") >> 11) / 2**53))
