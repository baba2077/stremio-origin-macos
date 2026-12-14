#!/usr/bin/env python3
# Generates AppIcon.icns for Stremio Origin on macOS (macOS HIG squircle icon with purple gradient + play mark).
# Usage: tools/macos/make-icon.py <out.icns>
import zlib, struct, sys, math, os, subprocess, tempfile, shutil

def write_png(path, W, H, px):
    raw = b''.join(b'\x00' + bytes(px[y * W * 4:(y + 1) * W * 4]) for y in range(H))
    def ch(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n'
                + ch(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0))
                + ch(b'IDAT', zlib.compress(raw, 9))
                + ch(b'IEND', b''))

def tri_d(x, y):
    A = (0.43, 0.31); B = (0.43, 0.69); C = (0.74, 0.50)
    def seg(p, q):
        ex, ey = q[0] - p[0], q[1] - p[1]
        t = max(0.0, min(1.0, ((x - p[0]) * ex + (y - p[1]) * ey) / (ex * ex + ey * ey)))
        return math.hypot(x - p[0] - t * ex, y - p[1] - t * ey)
    def side(p, q):
        return (x - p[0]) * (q[1] - p[1]) - (y - p[1]) * (q[0] - p[0])
    d = min(seg(A, B), seg(B, C), seg(C, A))
    inside = (side(A, B) <= 0 and side(B, C) <= 0 and side(C, A) <= 0) or \
             (side(A, B) >= 0 and side(B, C) >= 0 and side(C, A) >= 0)
    return -d if inside else d

def squircle_sdf(x, y, half, radius):
    # Rounded square matching Apple macOS app icon geometry (~80% canvas with 22.37% corner radius)
    qx = abs(x - 0.5) - (half - radius)
    qy = abs(y - 0.5) - (half - radius)
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - radius

def draw_master(W, path):
    S = 3
    px = bytearray(W * W * 4)
    half = 0.412
    rad = 0.185
    triR = 0.255
    for j in range(W):
        for i in range(W):
            r = g = b = a = 0.0
            for sj in range(S):
                for si in range(S):
                    x = (i + (si + 0.5) / S) / W
                    y = (j + (sj + 0.5) / S) / W
                    sd = squircle_sdf(x, y, half, rad)
                    if sd <= 0.0:
                        t = (y - (0.5 - half)) / (2.0 * half)
                        t = max(0.0, min(1.0, t))
                        cr = 0x6a + (0x2f - 0x6a) * t
                        cg = 0x45 + (0x1a - 0x45) * t
                        cb = 0xe0 + (0x9e - 0xe0) * t
                        li = 30.0 * max(0.0, 1.0 - t) / 255.0
                        cr += (255.0 - cr) * li
                        cg += (255.0 - cg) * li
                        cb += (255.0 - cb) * li
                        # Subtle top rim highlight
                        if sd > -0.008 and y < 0.5:
                            rim = (1.0 - abs(sd) / 0.008) * 0.22 * (1.0 - t)
                            cr += (255.0 - cr) * rim
                            cg += (255.0 - cg) * rim
                            cb += (255.0 - cb) * rim
                        u = (x - 0.5) / triR * 0.5 + 0.5
                        v = (y - 0.5) / triR * 0.5 + 0.5
                        if tri_d(u, v) < 0.045:
                            cr, cg, cb = 255.0, 255.0, 255.0
                        r += cr; g += cg; b += cb; a += 1.0
                    else:
                        # Soft drop shadow under macOS icon
                        sd_sh = squircle_sdf(x, y - 0.014, half, rad)
                        if sd_sh > 0.0 and sd_sh < 0.055:
                            sa = 0.34 * ((1.0 - sd_sh / 0.055) ** 2.2)
                            a += sa
            n = S * S
            if a > 0.0:
                idx = (j * W + i) * 4
                px[idx]     = min(255, int(r / a))
                px[idx + 1] = min(255, int(g / a))
                px[idx + 2] = min(255, int(b / a))
                px[idx + 3] = min(255, int(255.0 * a / n))
    write_png(path, W, W, px)

def main():
    out_icns = sys.argv[1]
    os.makedirs(os.path.dirname(os.path.abspath(out_icns)), exist_ok=True)
    tmp = tempfile.mkdtemp(prefix='sb_icns_')
    try:
        master = os.path.join(tmp, 'master_1024.png')
        draw_master(1024, master)
        # Standard Apple ICNS PNG chunks (macOS 10.7+): 16, 32, 64, 128, 256, 512, 1024 + @2x tags
        entries = [
            (b'icp4', 16),
            (b'icp5', 32),
            (b'icp6', 64),
            (b'ic07', 128),
            (b'ic11', 32),   # 16x16@2x
            (b'ic12', 64),   # 32x32@2x
            (b'ic13', 256),  # 128x128@2x
            (b'ic08', 256),
            (b'ic14', 512),  # 256x256@2x
            (b'ic09', 512),
            (b'ic10', 1024), # 512x512@2x
        ]
        cache = {}
        chunks = []
        for tag, sz in entries:
            if sz not in cache:
                if sz == 1024:
                    cache[sz] = open(master, 'rb').read()
                else:
                    dst = os.path.join(tmp, f'icon_{sz}.png')
                    subprocess.check_call(['sips', '-s', 'format', 'png', '-z', str(sz), str(sz), master, '--out', dst],
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    cache[sz] = open(dst, 'rb').read()
            data = cache[sz]
            chunks.append(tag + struct.pack('>I', 8 + len(data)) + data)
        body = b''.join(chunks)
        with open(out_icns, 'wb') as f:
            f.write(b'icns' + struct.pack('>I', 8 + len(body)) + body)
        print(f'== icon: {out_icns}')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == '__main__':
    main()
