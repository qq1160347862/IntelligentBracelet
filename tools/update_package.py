"""Build isolated update fixtures or sign a verified local release. No network."""
import argparse
import ctypes as c
from hashlib import sha256
from pathlib import Path
import re
import zipfile


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
PRIVATE = BUILD / "update-private.bin"
PUBLIC = BUILD / "update_key.inc"
SIGNING = ROOT / ".signing"
RELEASE_PRIVATE = SIGNING / "IntelligentBracelet.p256.dpapi"
RELEASE_PUBLIC = ROOT / "src" / "update_public_key.inc"
VERSION, REVISION = "1.5.0", 1500003
PLUGIN = "IntelligentBracelet.dll"
ENTRY = "bin/neko/plugins/" + PLUGIN
WORKSHOP = 3867049601
LIMIT = 32 * 1024 * 1024


def local(path):
    p = Path(path).resolve()
    if not p.is_relative_to(BUILD) or p == BUILD:
        raise ValueError(f"Test files must stay under {BUILD}")
    return p


# Python's standard library has no P-256 signing API. Reuse the same OS
# provider as the plugin. Only the fixture key may be stored unprotected.
_bcrypt = c.WinDLL("bcrypt.dll")
P, U, W = c.c_void_p, c.c_ulong, c.c_wchar_p


def function(name, *types):
    fn = getattr(_bcrypt, "BCrypt" + name)
    fn.argtypes = types
    fn.restype = c.c_long
    def call(*args):
        status = fn(*args)
        if status != 0:
            raise OSError(f"BCrypt{name} failed ({status & 0xffffffff:#x})")
    return call


open_provider = function("OpenAlgorithmProvider", P, W, W, U)
close_provider = function("CloseAlgorithmProvider", P, U)
generate = function("GenerateKeyPair", P, P, U, U)
finalize = function("FinalizeKeyPair", P, U)
export = function("ExportKey", P, P, W, P, U, P, U)
load = function("ImportKeyPair", P, P, W, P, P, U, U)
destroy = function("DestroyKey", P)
sign = function("SignHash", P, P, P, U, P, U, P, U)


def with_key(message=None, private=None):
    alg, key, size = P(), P(), U()
    open_provider(c.byref(alg), "ECDSA_P256", None, 0)
    try:
        if message is None:
            generate(alg, c.byref(key), 256, 0)
            finalize(key, 0)
            private = c.create_string_buffer(104)
            export(key, None, "ECCPRIVATEBLOB", private, 104, c.byref(size), 0)
            if size.value != 104:
                raise ValueError("Unexpected private key size")
            return private.raw
        if private is None:
            private = local(PRIVATE).read_bytes()
        if len(private) != 104:
            raise ValueError("Missing or damaged signing key")
        load(alg, None, "ECCPRIVATEBLOB", c.byref(key), private, 104, 0)
        signature = c.create_string_buffer(64)
        sign(key, None, sha256(message).digest(), 32, signature, 64, c.byref(size), 0)
        if size.value != 64:
            raise ValueError("Unexpected signature size")
        return signature.raw
    finally:
        if key:
            destroy(key)
        close_provider(alg, 0)


def public_include(blob):
    if len(blob) != 104 or blob[:8] != b"ECS2\x20\x00\x00\x00":
        raise ValueError("Invalid ECDSA_P256 private key")
    public = b"ECS1" + blob[4:72]
    return ", ".join(f"0x{x:02x}" for x in public) + "\n"


def dpapi(data, *, protect):
    """Use CurrentUser DPAPI. Never prompt or fall back to a machine-wide key."""
    class Blob(c.Structure):
        _fields_ = [("size", U), ("data", P)]
    api = c.WinDLL("crypt32.dll", use_last_error=True)
    transform = api.CryptProtectData if protect else api.CryptUnprotectData
    transform.argtypes = [c.POINTER(Blob), P, P, P, P, U, c.POINTER(Blob)]
    transform.restype = c.c_int
    free = c.WinDLL("kernel32.dll").LocalFree
    free.argtypes, free.restype = [P], P
    buf = c.create_string_buffer(data)
    source, result = Blob(len(data), c.addressof(buf)), Blob()
    try:
        if not transform(c.byref(source), None, None, None, None, 1, c.byref(result)):
            raise c.WinError(c.get_last_error())
        return c.string_at(result.data, result.size)
    finally:
        c.memset(buf, 0, len(data))
        if result.data:
            c.memset(result.data, 0, result.size)
            free(result.data)


def check_signing_paths():
    for path in (SIGNING, RELEASE_PRIVATE, RELEASE_PUBLIC):
        if path.resolve() != path or path.is_symlink():
            raise ValueError("Unexpected signing directory or file link")


def init_release_key():
    check_signing_paths()
    if RELEASE_PUBLIC.exists() or RELEASE_PRIVATE.exists():
        raise ValueError("Refusing to replace an existing release key")
    private = with_key()
    sealed = dpapi(private, protect=True)
    if dpapi(sealed, protect=False) != private:
        raise ValueError("Could not verify the protected release key")
    SIGNING.mkdir(exist_ok=True)
    with RELEASE_PRIVATE.open("xb") as f:
        f.write(sealed)
    with RELEASE_PUBLIC.open("x", encoding="ascii", newline="\n") as f:
        f.write(public_include(private))
    print("Created CurrentUser-protected signing key and public include.")


def make_key():
    BUILD.mkdir(exist_ok=True)
    if not local(PRIVATE).exists():
        with PRIVATE.open("xb") as f:
            f.write(with_key())
    inc = public_include(PRIVATE.read_bytes())
    if inc == RELEASE_PUBLIC.read_text("ascii"):
        raise ValueError("Test and release keys must be different")
    if not local(PUBLIC).exists() or PUBLIC.read_text("ascii") != inc:
        if PUBLIC.exists() and (PUBLIC.is_symlink() or PUBLIC.stat().st_nlink != 1):
            raise ValueError("Unexpected key include link")
        PUBLIC.write_text(inc, encoding="ascii")


def write_zip(path, data, comment, method=zipfile.ZIP_STORED):
    out = local(path)
    if (out.suffix.lower() != ".zip" or ":" in out.name or
            (out.exists() and out.stat().st_nlink != 1)):
        raise ValueError("Expected an independent local .zip")
    out.parent.mkdir(parents=True, exist_ok=True)
    # The single payload can also be inspected with a regular ZIP viewer.
    # A signed ASCII archive comment leaves the install tree free of metadata.
    with zipfile.ZipFile(out, "w", allowZip64=False) as z:
        info = zipfile.ZipInfo(ENTRY)
        info.create_system = 0
        info.external_attr = 0x20
        z.writestr(info, data, compress_type=method)
        z.comment = comment
    return out


def archive(path, data, build, version, *, target=PLUGIN, workshop=WORKSHOP, corrupt=False, private=None):
    if not 1 <= len(data) <= LIMIT or not 1 <= build <= 0xffffffff:
        raise ValueError("Invalid DLL size or build")
    if not re.fullmatch(r"(?:0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){2}(?:-dev(?:\.(?:0|[1-9][0-9]{0,7}))?)?", version):
        raise ValueError("Expected X.Y.Z or X.Y.Z-dev[.N]")
    manifest = (f"IBUP/1\nworkshop={workshop}\ntarget={target}\narch=x86\napi=2\nbuild={build}\n"
                f"version={version}\nsize={len(data)}\nsha256={sha256(data).hexdigest()}\n").encode("ascii")
    signature = with_key(manifest, private)
    if corrupt:
        signature = bytes([signature[0] ^ 1]) + signature[1:]
    out = write_zip(path, data, manifest + b"signature=" + signature.hex().encode("ascii") + b"\n")
    print(f"{out.name}  build {build}  {version}  {len(data)} bytes")


def release():
    check_signing_paths()
    private = dpapi(RELEASE_PRIVATE.read_bytes(), protect=False)
    if public_include(private) != RELEASE_PUBLIC.read_text("ascii"):
        raise ValueError("This account key does not match the pinned public key")
    data = local(BUILD / PLUGIN).read_bytes()
    if b"ECS1" + private[4:72] not in data or b"IB_LAB_FAIL_PROMOTE" in data:
        raise ValueError("Staged DLL does not carry the release trust anchor")
    archive(BUILD / "release" / "IntelligentBracelet.zip", data, REVISION, VERSION,
            private=private)


def main():
    args = argparse.ArgumentParser(description=__doc__)
    commands = args.add_subparsers(dest="command", required=True)
    commands.add_parser("key")
    commands.add_parser("init-release-key")
    commands.add_parser("release")
    pack = commands.add_parser("pack")
    pack.add_argument("--version", required=True)
    pack.add_argument("--build", required=True, type=int)
    pack.add_argument("--out", required=True)
    for p in (pack, commands.add_parser("fixtures")):
        p.add_argument("--dll", required=True, type=Path)
    opts = args.parse_args()
    if opts.command == "init-release-key":
        init_release_key()
        return
    if opts.command == "release":
        release()
        return
    if opts.command == "key":
        make_key()
        return
    if opts.dll.stat().st_size > LIMIT:
        raise ValueError("DLL exceeds size limit")
    data = opts.dll.read_bytes()
    if opts.command == "pack":
        archive(opts.out, data, opts.build, opts.version)
        return
    dest = BUILD / "update-tests"
    def fixture(name, contents, **kwargs):
        archive(dest / name, contents, REVISION, VERSION, **kwargs)
    fixture("good.zip", data)
    write_zip(dest / "legacy.zip", data, b"", zipfile.ZIP_DEFLATED)
    fixture("workshop.zip", b"invalid", workshop=0)
    fixture("target.zip", b"invalid", target="Other.dll")
    fixture("signature.zip", b"invalid", corrupt=True)
    fixture("invalid.zip", b"invalid")
    fixture("truncated.zip", data[:1024])
    archive(dest / "identity.zip", data, REVISION + 1, VERSION)
    offset = int.from_bytes(data[60:64], "little") + 4
    fixture("machine.zip", data[:offset] + b"\x64\x86" + data[offset+2:])
    bad = data.replace(b"GetL4NPluginInstance\x00", b"GetX4NPluginInstance\x00")
    if bad == data:
        raise ValueError("Fixture lacks the L4N export")
    fixture("export.zip", bad)


if __name__ == "__main__":
    main()
