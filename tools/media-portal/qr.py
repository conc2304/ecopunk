"""Minimal QR Code encoder (byte mode, error-correction L or M, versions 1-20), stdlib only.

Written for the upload portal: it turns a short LAN URL into a module matrix the runtime draws.
Algorithm follows ISO/IEC 18004 (data segments, Reed-Solomon over GF(256)/0x11D, 8 mask patterns
with the standard penalty score, format + version information). Validated by decoding the output
with an independent decoder in test_portal.py (macOS only) and by structural checks everywhere.
"""

# (ecc codewords per block, number of blocks) indexed by version 1..20
_ECC_PER_BLOCK = {
    "L": [None, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28],
    "M": [None, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26],
}
_NUM_BLOCKS = {
    "L": [None, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8],
    "M": [None, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16],
}
_FORMAT_BITS = {"L": 1, "M": 0}
MAX_VERSION = 20


def _raw_data_modules(ver):
    # Data modules (function patterns excluded), standard closed form.
    result = (16 * ver + 128) * ver + 64
    if ver >= 2:
        n_align = ver // 7 + 2
        result -= (25 * n_align - 10) * n_align - 55
        if ver >= 7:
            result -= 36
    return result


def _num_data_codewords(ver, ecc):
    return _raw_data_modules(ver) // 8 - _ECC_PER_BLOCK[ecc][ver] * _NUM_BLOCKS[ecc][ver]


def _gf_mul(x, y):
    z = 0
    for i in range(7, -1, -1):
        z = (z << 1) ^ ((z >> 7) * 0x11D)
        z ^= ((y >> i) & 1) * x
    return z


def _rs_divisor(degree):
    result = [0] * (degree - 1) + [1]
    root = 1
    for _ in range(degree):
        for j in range(degree):
            result[j] = _gf_mul(result[j], root)
            if j + 1 < degree:
                result[j] ^= result[j + 1]
        root = _gf_mul(root, 0x02)
    return result


def _rs_remainder(data, divisor):
    result = [0] * len(divisor)
    for b in data:
        factor = b ^ result.pop(0)
        result.append(0)
        for i, c in enumerate(divisor):
            result[i] ^= _gf_mul(c, factor)
    return result


def _add_ecc_and_interleave(data, ver, ecc):
    n_blocks = _NUM_BLOCKS[ecc][ver]
    block_ecc_len = _ECC_PER_BLOCK[ecc][ver]
    raw_codewords = _raw_data_modules(ver) // 8
    n_short = n_blocks - raw_codewords % n_blocks
    short_len = raw_codewords // n_blocks
    blocks = []
    divisor = _rs_divisor(block_ecc_len)
    k = 0
    for i in range(n_blocks):
        length = short_len - block_ecc_len + (0 if i < n_short else 1)
        dat = data[k:k + length]
        k += length
        e = _rs_remainder(dat, divisor)
        if i < n_short:
            dat = dat + [0]  # placeholder so data columns line up
        blocks.append(dat + e)
    out = []
    for i in range(len(blocks[0])):
        for j, blk in enumerate(blocks):
            if i != short_len - block_ecc_len or j >= n_short:
                out.append(blk[i])
    return out


def _align_positions(ver):
    if ver == 1:
        return []
    n = ver // 7 + 2
    step = 26 if ver == 32 else (ver * 4 + n * 2 + 1) // (n * 2 - 2) * 2
    result = [ver * 4 + 10 - i * step for i in range(n - 1)] + [6]
    return list(reversed(result))


class _Grid:
    def __init__(self, ver):
        self.size = ver * 4 + 17
        self.mod = [[False] * self.size for _ in range(self.size)]
        self.func = [[False] * self.size for _ in range(self.size)]

    def set_func(self, x, y, dark):
        self.mod[y][x] = dark
        self.func[y][x] = True


def _draw_function_patterns(g, ver, ecc, mask):
    size = g.size
    for i in range(size):
        g.set_func(6, i, i % 2 == 0)
        g.set_func(i, 6, i % 2 == 0)

    def finder(cx, cy):
        for dy in range(-4, 5):
            for dx in range(-4, 5):
                xx, yy = cx + dx, cy + dy
                if 0 <= xx < size and 0 <= yy < size:
                    dist = max(abs(dx), abs(dy))
                    g.set_func(xx, yy, dist not in (2, 4))

    finder(3, 3)
    finder(size - 4, 3)
    finder(3, size - 4)
    pos = _align_positions(ver)
    n = len(pos)
    for i in range(n):
        for j in range(n):
            if (i == 0 and j == 0) or (i == 0 and j == n - 1) or (i == n - 1 and j == 0):
                continue
            for dy in range(-2, 3):
                for dx in range(-2, 3):
                    g.set_func(pos[i] + dx, pos[j] + dy, max(abs(dx), abs(dy)) != 1)
    _draw_format_bits(g, ecc, mask)
    _draw_version(g, ver)


def _draw_format_bits(g, ecc, mask):
    size = g.size
    data = _FORMAT_BITS[ecc] << 3 | mask
    rem = data
    for _ in range(10):
        rem = (rem << 1) ^ ((rem >> 9) * 0x537)
    bits = (data << 10 | rem) ^ 0x5412

    def bit(i):
        return ((bits >> i) & 1) != 0

    for i in range(0, 6):
        g.set_func(8, i, bit(i))
    g.set_func(8, 7, bit(6))
    g.set_func(8, 8, bit(7))
    g.set_func(7, 8, bit(8))
    for i in range(9, 15):
        g.set_func(14 - i, 8, bit(i))
    for i in range(0, 8):
        g.set_func(size - 1 - i, 8, bit(i))
    for i in range(8, 15):
        g.set_func(8, size - 15 + i, bit(i))
    g.set_func(8, size - 8, True)


def _draw_version(g, ver):
    if ver < 7:
        return
    rem = ver
    for _ in range(12):
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25)
    bits = ver << 12 | rem
    for i in range(18):
        b = ((bits >> i) & 1) != 0
        a = g.size - 11 + i % 3
        c = i // 3
        g.set_func(a, c, b)
        g.set_func(c, a, b)


def _draw_codewords(g, data):
    size = g.size
    i = 0
    for right in range(size - 1, 0, -2):
        if right <= 6:
            right -= 1
        for vert in range(size):
            for j in range(2):
                x = right - j
                upward = ((right + 1) & 2) == 0
                y = size - 1 - vert if upward else vert
                if not g.func[y][x] and i < len(data) * 8:
                    g.mod[y][x] = ((data[i >> 3] >> (7 - (i & 7))) & 1) != 0
                    i += 1


def _apply_mask(g, mask):
    size = g.size
    for y in range(size):
        for x in range(size):
            if mask == 0:
                inv = (x + y) % 2 == 0
            elif mask == 1:
                inv = y % 2 == 0
            elif mask == 2:
                inv = x % 3 == 0
            elif mask == 3:
                inv = (x + y) % 3 == 0
            elif mask == 4:
                inv = (x // 3 + y // 2) % 2 == 0
            elif mask == 5:
                inv = x * y % 2 + x * y % 3 == 0
            elif mask == 6:
                inv = (x * y % 2 + x * y % 3) % 2 == 0
            else:
                inv = ((x + y) % 2 + x * y % 3) % 2 == 0
            if inv and not g.func[y][x]:
                g.mod[y][x] = not g.mod[y][x]


def _penalty(g):
    size = g.size
    m = g.mod
    score = 0

    def runs(line):
        s = 0
        run = 1
        for k in range(1, size):
            if line[k] == line[k - 1]:
                run += 1
            else:
                if run >= 5:
                    s += 3 + (run - 5)
                run = 1
        if run >= 5:
            s += 3 + (run - 5)
        return s

    def finder_like(line):
        s = 0
        pat1 = [True, False, True, True, True, False, True, False, False, False, False]
        pat2 = list(reversed(pat1))
        for k in range(size - 10):
            seg = line[k:k + 11]
            if seg == pat1 or seg == pat2:
                s += 40
        return s

    for y in range(size):
        score += runs(m[y]) + finder_like(m[y])
    for x in range(size):
        col = [m[y][x] for y in range(size)]
        score += runs(col) + finder_like(col)
    for y in range(size - 1):
        for x in range(size - 1):
            if m[y][x] == m[y][x + 1] == m[y + 1][x] == m[y + 1][x + 1]:
                score += 3
    dark = sum(row.count(True) for row in m)
    total = size * size
    k = (abs(dark * 20 - total * 10) + total - 1) // total - 1
    return score + k * 10


def encode(text, ecc="M"):
    """Return the module matrix (list of rows of bool, True = dark) WITHOUT quiet zone.

    Picks the smallest version that fits and the best of the 8 masks. Raises ValueError if the text
    does not fit versions 1..MAX_VERSION at the requested level (falls back from M to L first)."""
    data_bytes = text.encode("utf-8")
    for level in ([ecc, "L"] if ecc == "M" else [ecc]):
        for ver in range(1, MAX_VERSION + 1):
            capacity_bits = _num_data_codewords(ver, level) * 8
            count_bits = 8 if ver <= 9 else 16
            need = 4 + count_bits + 8 * len(data_bytes)
            if need <= capacity_bits:
                break
        else:
            continue
        break
    else:
        raise ValueError("text too long for a QR code up to version %d" % MAX_VERSION)

    bits = []

    def put(val, n):
        for i in range(n - 1, -1, -1):
            bits.append((val >> i) & 1)

    put(0b0100, 4)
    put(len(data_bytes), count_bits)
    for b in data_bytes:
        put(b, 8)
    put(0, min(4, capacity_bits - len(bits)))
    while len(bits) % 8:
        bits.append(0)
    pad = [0xEC, 0x11]
    k = 0
    while len(bits) < capacity_bits:
        put(pad[k % 2], 8)
        k += 1
    codewords = [sum(bit << (7 - j) for j, bit in enumerate(bits[i:i + 8])) for i in range(0, len(bits), 8)]
    final = _add_ecc_and_interleave(codewords, ver, level)

    best = None
    for mask in range(8):
        g = _Grid(ver)
        _draw_function_patterns(g, ver, level, mask)
        _draw_codewords(g, final)
        _apply_mask(g, mask)
        _draw_format_bits(g, level, mask)  # redraw so the mask pass cannot disturb it
        p = _penalty(g)
        if best is None or p < best[0]:
            best = (p, g.mod)
    return [row[:] for row in best[1]]


def to_rows(matrix):
    """Matrix -> list of strings of '0'/'1' (compact for JSON)."""
    return ["".join("1" if c else "0" for c in row) for row in matrix]
