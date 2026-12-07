"""H.264 MP4 writer using the system libx264 (ctypes; no headers needed) and a minimal MP4 muxer.

x264 parameters are set by name (x264_param_parse); only width/height/csp and the picture planes
need struct offsets, which are checked at start-up against x264's defaults (ABI build 165).
Output: High profile, yuv420p, BT.709 limited range, no B-frames, constant frame rate, moov first
("faststart"), as X/Twitter recommend.
"""
import ctypes, struct
import numpy as np

_x = ctypes.CDLL("libx264.so.165")
_x.x264_encoder_open_165.restype = ctypes.c_void_p
_x.x264_encoder_open_165.argtypes = [ctypes.c_void_p]
_x.x264_encoder_encode.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_int), ctypes.c_void_p, ctypes.c_void_p]
_x.x264_encoder_delayed_frames.argtypes = [ctypes.c_void_p]
_x.x264_encoder_close.argtypes = [ctypes.c_void_p]
_x.x264_picture_alloc.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
_x.x264_picture_clean.argtypes = [ctypes.c_void_p]
_x.x264_param_parse.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
_x.x264_param_default_preset.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
_x.x264_param_apply_profile.argtypes = [ctypes.c_void_p, ctypes.c_char_p]

CSP_I420 = 0x0002
OFF_W, OFF_H, OFF_CSP, OFF_DEPTH = 28, 32, 36, 40  # x264_param_t
OFF_PTS, OFF_STRIDE, OFF_PLANE = 16, 48, 64         # x264_picture_t
OFF_NAL_PAYLOAD_LEN, OFF_NAL_PAYLOAD = 20, 24       # x264_nal_t


def rgb_to_i420(rgb):
    """uint8 HxWx3 sRGB -> Y, U, V planes, BT.709 limited range."""
    f = rgb.astype(np.float32)
    r, g, b = f[..., 0], f[..., 1], f[..., 2]
    y = 16 + (0.2126 * r + 0.7152 * g + 0.0722 * b) * (219 / 255)
    u = 128 + (-0.1146 * r - 0.3854 * g + 0.5 * b) * (224 / 255)
    v = 128 + (0.5 * r - 0.4542 * g - 0.0458 * b) * (224 / 255)
    h, w = y.shape
    u = u.reshape(h // 2, 2, w // 2, 2).mean(axis=(1, 3))
    v = v.reshape(h // 2, 2, w // 2, 2).mean(axis=(1, 3))
    q = lambda a: np.clip(np.rint(a), 0, 255).astype(np.uint8)
    return q(y), q(u), q(v)


def _nals(annexb):
    """Split an Annex-B byte string into NAL units (without start codes)."""
    out, i, n = [], 0, len(annexb)
    starts = []
    while True:
        j = annexb.find(b"\x00\x00\x01", i)
        if j < 0: break
        starts.append(j + 3); i = j + 3
    for k, s in enumerate(starts):
        e = starts[k + 1] - 3 if k + 1 < len(starts) else n
        nal = annexb[s:e]
        while nal.endswith(b"\x00") and k + 1 < len(starts): nal = nal[:-1]
        out.append(nal)
    return out


class Writer:
    def __init__(self, path, w, h, fps=30, crf=16, preset=b"slow", tune=b"animation"):
        assert w % 2 == 0 and h % 2 == 0
        self.path, self.w, self.h, self.fps = path, w, h, fps
        self.par = ctypes.create_string_buffer(4096)
        if _x.x264_param_default_preset(self.par, preset, tune) < 0: raise RuntimeError("preset")
        i32 = lambda off: struct.unpack_from("<i", self.par.raw, off)[0]
        if i32(OFF_CSP) != CSP_I420 or i32(OFF_DEPTH) != 8: raise RuntimeError("x264_param_t layout mismatch")
        ctypes.memmove(ctypes.addressof(self.par) + OFF_W, struct.pack("<ii", w, h), 8)
        for k, v in [("fps", str(fps)), ("crf", str(crf)), ("bframes", "0"), ("keyint", str(fps * 4)),
                     ("repeat-headers", "1"), ("annexb", "1"), ("colorprim", "bt709"), ("transfer", "bt709"),
                     ("colormatrix", "bt709"), ("fullrange", "off"), ("threads", "0")]:
            if _x.x264_param_parse(self.par, k.encode(), v.encode()) != 0: raise RuntimeError("param " + k)
        if _x.x264_param_apply_profile(self.par, b"high") < 0: raise RuntimeError("profile")
        self.enc = _x.x264_encoder_open_165(self.par)
        if not self.enc: raise RuntimeError("x264_encoder_open")
        self.pic = ctypes.create_string_buffer(1024)
        if _x.x264_picture_alloc(self.pic, CSP_I420, w, h) < 0: raise RuntimeError("picture_alloc")
        self.pout = ctypes.create_string_buffer(1024)
        self.samples, self.keys, self.sps, self.pps, self.n = [], [], None, None, 0

    def _collect(self, size, nal):
        if size <= 0: return
        first = ctypes.cast(nal, ctypes.c_void_p).value
        p = ctypes.c_void_p.from_address(first + OFF_NAL_PAYLOAD).value
        data = ctypes.string_at(p, size)  # x264 emits the frame's NALs contiguously
        sample, key = b"", False
        for u in _nals(data):
            t = u[0] & 0x1f
            if t == 7: self.sps = u; continue
            if t == 8: self.pps = u; continue
            if t == 5: key = True
            sample += struct.pack(">I", len(u)) + u
        self.samples.append(sample)
        if key: self.keys.append(len(self.samples))

    def frame(self, rgb):
        y, u, v = rgb_to_i420(np.ascontiguousarray(rgb[..., :3]))
        base = ctypes.addressof(self.pic)
        for i, plane in enumerate((y, u, v)):
            stride = struct.unpack_from("<i", self.pic.raw, OFF_STRIDE + 4 * i)[0]
            dst = ctypes.c_void_p.from_address(base + OFF_PLANE + 8 * i).value
            ph, pw = plane.shape
            if stride == pw: ctypes.memmove(dst, plane.tobytes(), pw * ph)
            else:
                for r in range(ph): ctypes.memmove(dst + r * stride, plane[r].tobytes(), pw)
        ctypes.memmove(base + OFF_PTS, struct.pack("<q", self.n), 8)
        self.n += 1
        nal, nn = ctypes.c_void_p(), ctypes.c_int()
        self._collect(_x.x264_encoder_encode(self.enc, ctypes.byref(nal), ctypes.byref(nn), self.pic, self.pout), nal)

    def close(self):
        nal, nn = ctypes.c_void_p(), ctypes.c_int()
        while _x.x264_encoder_delayed_frames(self.enc) > 0:
            self._collect(_x.x264_encoder_encode(self.enc, ctypes.byref(nal), ctypes.byref(nn), None, self.pout), nal)
        _x.x264_picture_clean(self.pic)
        _x.x264_encoder_close(self.enc)
        _mux(self.path, self.w, self.h, self.fps, self.samples, self.keys, self.sps, self.pps)


def _box(t, *parts): b = b"".join(parts); return struct.pack(">I", 8 + len(b)) + t + b
def _full(t, ver, flags, *parts): return _box(t, struct.pack(">I", (ver << 24) | flags), *parts)

MATRIX = struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000)


def _mux(path, w, h, fps, samples, keys, sps, pps):
    ts = fps * 512; n = len(samples); dur = n * 512; dur_ms = n * 1000 // fps
    avcc = _box(b"avcC", bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]), struct.pack(">H", len(sps)), sps,
                b"\x01", struct.pack(">H", len(pps)), pps)
    colr = _box(b"colr", b"nclx", struct.pack(">HHHB", 1, 1, 1, 0))
    avc1 = _box(b"avc1", b"\0" * 6, struct.pack(">H", 1), b"\0" * 16, struct.pack(">HH", w, h),
                struct.pack(">II", 0x480000, 0x480000), b"\0" * 4, struct.pack(">H", 1), b"\0" * 32,
                struct.pack(">Hh", 0x18, -1), avcc, colr)

    def moov(mdat_off):
        stbl = _box(b"stbl",
                    _full(b"stsd", 0, 0, struct.pack(">I", 1), avc1),
                    _full(b"stts", 0, 0, struct.pack(">III", 1, n, 512)),
                    _full(b"stss", 0, 0, struct.pack(">I", len(keys)), b"".join(struct.pack(">I", k) for k in keys)),
                    _full(b"stsc", 0, 0, struct.pack(">IIII", 1, 1, n, 1)),
                    _full(b"stsz", 0, 0, struct.pack(">II", 0, n), b"".join(struct.pack(">I", len(s)) for s in samples)),
                    _full(b"stco", 0, 0, struct.pack(">II", 1, mdat_off)))
        minf = _box(b"minf", _full(b"vmhd", 0, 1, b"\0" * 8),
                    _box(b"dinf", _full(b"dref", 0, 0, struct.pack(">I", 1), _full(b"url ", 0, 1))), stbl)
        mdia = _box(b"mdia", _full(b"mdhd", 0, 0, struct.pack(">IIIIHH", 0, 0, ts, dur, 0x55C4, 0)),
                    _full(b"hdlr", 0, 0, b"\0" * 4, b"vide", b"\0" * 12, b"VideoHandler\0"), minf)
        tkhd = _full(b"tkhd", 0, 3, struct.pack(">IIIII", 0, 0, 1, 0, dur_ms), b"\0" * 8,
                     struct.pack(">hhhH", 0, 0, 0, 0), MATRIX, struct.pack(">II", w << 16, h << 16))
        mvhd = _full(b"mvhd", 0, 0, struct.pack(">IIIIIH", 0, 0, 1000, dur_ms, 0x10000, 0x100), b"\0" * 10,
                     MATRIX, b"\0" * 24, struct.pack(">I", 2))
        return _box(b"moov", mvhd, _box(b"trak", tkhd, mdia))

    ftyp = _box(b"ftyp", b"isom", struct.pack(">I", 0x200), b"isomiso2avc1mp41")
    mlen = len(moov(0))
    data = b"".join(samples)
    with open(path, "wb") as f:
        f.write(ftyp); f.write(moov(len(ftyp) + mlen + 8))
        f.write(struct.pack(">I", 8 + len(data)) + b"mdat"); f.write(data)
