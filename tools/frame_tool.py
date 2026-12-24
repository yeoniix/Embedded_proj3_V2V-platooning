# 사용: python frame_tool.py COM5 115200 (Uno 직결은 38400, ESP32 스니퍼는 921600)
import serial, struct, sys, threading, time

TYPES = {0x01: 'BEACON', 0x02: 'LEADER', 0x0F: 'HB', 0x20: 'EBRAKE', 0x21: 'CAR_CMD',
         0x50: 'SIGNAL', 0x51: 'ZONE_CMD', 0x52: 'ALL_RED', 0x53: 'STOPLINE'}
SIG = {0: 'G', 1: 'Y', 2: 'R', 3: 'BLINK'}
state = {'hb': False, 'beacon': False, 'flags': 0x03, 'quiet': False, 'mseq': 0}
stats = {}  # (src, type) -> [받음, 빠짐, 마지막 seq]


def build(t, src, seq, payload=b''):
    body = bytes([t, src, seq & 0xFF, len(payload)]) + payload
    chk = 0
    for b in body:
        chk ^= b
    return bytes([0xAA]) + body + bytes([chk])


def describe(t, p):
    if t == 0x01 and len(p) == 4:
        cyc, fl, sig = struct.unpack('<HBB', p)
        return f'cyc={cyc} run={fl & 1} v2v={fl >> 1 & 1} inv={fl >> 2 & 1} zone={fl >> 3 & 1} sig={SIG.get(sig)}'
    if t == 0x02 and len(p) == 2:
        return f'pwm={p[0]}% mode={p[1]}'
    if t == 0x50 and len(p) == 2:
        return f'sig={SIG.get(p[0])} cars={p[1]}'
    if t == 0x21 and len(p) == 3:   # 12/11 정지선 명령
        tgt = 'ALL' if p[0] == 0xFF else p[0]
        return f'target={tgt} cmd={ {1: "STOP", 2: "RESUME"}.get(p[1], p[1]) } token={p[2]}'
    if t == 0x53 and len(p) == 5:   # 12/11 정지선 보고
        fl = p[4]
        names = [n for b, n in ((1, 'OCC'), (2, 'OVERFLOW'), (4, 'ENTRY_MISSED'), (8, 'UNKNOWN')) if fl & b]
        return f'epoch={p[0]} arrivals={p[1]} car@line={p[2]} entries={p[3]} {"|".join(names)}'
    return p.hex(' ')


def count(src, t, seq):
    s = stats.setdefault((src, t), [0, 0, None])
    if s[2] is not None and seq != s[2]:
        gap = (seq - s[2] - 1) & 0xFF
        if gap < 100:  # 큰 점프는 재부팅으로 보고 무시
            s[1] += gap
    if seq != s[2]:
        s[0] += 1  # 같은 seq(EBRAKE 반복)는 한 번만 셈
    s[2] = seq


def reader(ser):
    buf = bytearray()
    while True:
        buf += ser.read(ser.in_waiting or 1)
        while True:
            i = buf.find(0xAA)
            if i < 0:
                buf.clear(); break
            del buf[:i]
            if len(buf) < 5:
                break
            if buf[4] > 8:
                del buf[0]; continue
            n = 6 + buf[4]
            if len(buf) < n:
                break
            f = bytes(buf[:n]); del buf[:n]
            chk = 0
            for b in f[1:-1]:
                chk ^= b
            if chk != f[-1]:
                print('체크섬 오류', f.hex(' ')); continue
            t, src, seq, p = f[1], f[2], f[3], f[5:-1]
            count(src, t, seq)
            if state['quiet'] and t in (0x01, 0x02, 0x0F):
                continue
            ms = int(time.time() * 1000) % 100000
            print(f'{ms:05d} {TYPES.get(t, hex(t)):8s} src={src} seq={seq:3d} {describe(t, p)}')


def ticker(ser):
    seq = 0
    while True:
        if state['beacon']:  # Zybo 흉내: src=0
            ser.write(build(0x01, 0, seq, struct.pack('<HBB', seq & 0xFFFF, state['flags'], 0)))
        if state['hb'] and seq % 2 == 0:
            ser.write(build(0x0F, 0, seq))
        seq += 1
        time.sleep(0.1)


def report():
    while True:
        time.sleep(5)
        for (src, t), (ok, lost, _) in sorted(stats.items()):
            if t in (0x01, 0x02, 0x50):
                print(f' [통계] {TYPES[t]} src={src}: 받음 {ok}, 빠짐 {lost} ({100 * lost / max(ok + lost, 1):.1f}%)')


def main():
    port = sys.argv[1]
    baud = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
    ser = serial.Serial(port, baud, timeout=0.02)
    for fn in (reader, ticker):
        threading.Thread(target=fn, args=(ser,), daemon=True).start()
    threading.Thread(target=report, daemon=True).start()
    print('h HB | b 비콘 | v V2V | i 반전 | z 다리 | e EBRAKE | r 리셋 | a ALL_RED | q 조용히 | x 종료')
    print('정지선 시험: s1~s3 = 그 차에 새 STOP | g1~g3 = 그 차 RESUME | S1~S3 = 마지막 STOP 다시(늦은 STOP 흉내) | gA = 전체 RESUME')
    while True:
        k = input().strip()
        m = state['mseq'] = (state['mseq'] + 1) & 0xFF
        if k == 'h': state['hb'] = not state['hb']
        elif k == 'b': state['beacon'] = not state['beacon']
        elif k == 'v': state['flags'] ^= 0x02
        elif k == 'i': state['flags'] ^= 0x04
        elif k == 'z': state['flags'] ^= 0x08
        elif k == 'e':
            for _ in range(3):
                ser.write(build(0x20, 0, m, bytes([2]))); time.sleep(0.003)
        elif k == 'r': ser.write(build(0x51, 0, m, bytes([1])))
        elif k == 'a': ser.write(build(0x52, 0, m))
        elif k == 'q': state['quiet'] = not state['quiet']
        elif len(k) == 2 and k[0] in 'sgS' and k[1] in '123A':
            tgt = 0xFF if k[1] == 'A' else int(k[1])
            toks = state.setdefault('tok', {})
            if k[0] == 's':                      # 새 대기: 새 token
                state['tnext'] = state.get('tnext', 0) % 254 + 1
                toks[tgt] = state['tnext']
            tok = 0 if tgt == 0xFF else toks.get(tgt, 1)
            cmd = 2 if k[0] == 'g' else 1
            print(f'CAR_CMD target={k[1]} cmd={"RESUME" if cmd == 2 else "STOP"} token={tok}')
            pkt = build(0x21, 0, m, bytes([tgt, cmd, tok]))
            for _ in range(3):
                ser.write(pkt); time.sleep(0.003)
        elif k == 'x': break
        print('상태:', {k2: state[k2] for k2 in ('hb', 'beacon', 'quiet')}, f'flags=0x{state["flags"]:02X}')


if __name__ == '__main__':
    main()
