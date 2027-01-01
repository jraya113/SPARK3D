#!/usr/bin/env python3
"""Signs the packages of a release, so that Spark Designer can check what it downloads as an update.

    python scripts/sign_release.py FOLDER --tag v1.2.3 --key E:/spark3d-release.key
    python scripts/sign_release.py --new-key E:/spark3d-release.key

The first one writes SHA256SUMS and SHA256SUMS.minisig into the folder with the packages. Upload both
with them. Everyone can check them with minisign too, or with `sha256sum -c SHA256SUMS`.

The second one makes the key, once. It asks for a password, writes the private key to that file, and
the public one into services/updates/release_key.pub, which gets into the program. Keep the private
key on a USB stick or in a password manager, never in this repository. Without it, installed copies
of Spark Designer accept no further updates.

Needs the program openssl, 3.0 or newer. On Windows, it comes with Git in C:/Program Files/Git/usr/bin.
"""

import argparse
import base64
import getpass
import hashlib
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PUBLIC_KEY = ROOT / "services" / "updates" / "release_key.pub"
SUMS = "SHA256SUMS"
SIGNATURE = "SHA256SUMS.minisig"


def openssl(arguments, password, program):
    """Gives what openssl writes. The password goes through its input, where no list of programs shows it."""
    done = subprocess.run([program, *arguments], input=(password + "\n").encode(), capture_output=True, check=False)
    if done.returncode:
        raise SystemExit(f"openssl: {done.stderr.decode(errors='replace').strip() or 'failed'}")
    return done.stdout


def public_key(key, password, program="openssl"):
    """The 32 bytes of the public key are the last ones of this format."""
    return openssl(["pkey", "-in", str(key), "-passin", "stdin", "-pubout", "-outform", "DER"], password, program)[-32:]


def key_id(public):
    """Tells keys apart. Minisign takes any 8 bytes."""
    return hashlib.sha256(public).digest()[:8]


def base64_line(data):
    return base64.b64encode(data).decode() + "\n"


def sign(message, key, password, program="openssl"):
    with tempfile.TemporaryDirectory() as work:
        file = Path(work, "message")
        file.write_bytes(message)
        return openssl(["pkeyutl", "-sign", "-rawin", "-in", str(file), "-inkey", str(key), "-passin", "stdin"], password, program)


def minisign(content, comment, key, password, program="openssl"):
    """A signature in the format of minisign, of the hash of the content and of the comment."""
    signature = sign(hashlib.blake2b(content).digest(), key, password, program)
    return ("untrusted comment: signature of a release of Spark Designer\n"
            + base64_line(b"ED" + key_id(public_key(key, password, program)) + signature)
            + f"trusted comment: {comment}\n"
            + base64_line(sign(signature + comment.encode(), key, password, program)))


def sum_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        while block := file.read(1 << 20):
            digest.update(block)
    return digest.hexdigest()


def make_key(key, password, public_file=PUBLIC_KEY, program="openssl"):
    if key.resolve().is_relative_to(ROOT):
        raise SystemExit("The private key must not be in the repository")
    if key.exists():
        raise SystemExit(f"{key.name} is there already. A new key would lock out all installed copies")
    openssl(["genpkey", "-algorithm", "ED25519", "-aes-256-cbc", "-pass", "stdin", "-out", str(key)], password, program)
    key.chmod(0o600)
    public = public_key(key, password, program)
    public_file.write_text("untrusted comment: The key of the releases of Spark Designer\n"
                           + base64_line(b"Ed" + key_id(public) + public), encoding="utf-8", newline="\n")


def sign_folder(folder, tag, key, password, program="openssl"):
    if not re.fullmatch(r"v\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?", tag):
        raise SystemExit("The tag must look like v1.2.3 or v1.2.3-review.1")
    files = [f for f in sorted(folder.iterdir()) if f.is_file() and f.name not in (SUMS, SIGNATURE)]
    others = [f.name for f in files if tag not in f.name]
    if not files or others:
        raise SystemExit(f"These files are not of {tag}: {', '.join(others)}" if others else f"{folder} is empty")
    sums = "".join(f"{sum_of(f)}  {f.name}\n" for f in files).encode()
    signature = minisign(sums, f"Spark Designer {tag}", key, password, program)
    (folder / SUMS).write_bytes(sums)
    (folder / SIGNATURE).write_bytes(signature.encode())
    return [f.name for f in files]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path, nargs="?")
    parser.add_argument("--tag", default="")
    parser.add_argument("--key", type=Path)
    parser.add_argument("--new-key", type=Path)
    parser.add_argument("--openssl", default="openssl")
    options = parser.parse_args()
    if options.new_key:
        password = getpass.getpass("New password for the key: ")
        if len(password) < 8 or password != getpass.getpass("Once more: "):
            raise SystemExit("The password needs 8 letters, twice the same")
        make_key(options.new_key, password, program=options.openssl)
        print(f"Wrote the public key to {PUBLIC_KEY.relative_to(ROOT)}. Commit that file, and keep the other one safe.")
        return
    if not (options.folder and options.key and options.tag):
        parser.error("give the folder, --tag and --key, or --new-key")
    password = getpass.getpass("Password of the key: ")
    if PUBLIC_KEY.read_text(encoding="utf-8").splitlines()[1:] != [
            base64_line(b"Ed" + key_id(public := public_key(options.key, password, options.openssl)) + public).strip()]:
        raise SystemExit("This is not the key that is in the program (services/updates/release_key.pub)")
    names = sign_folder(options.folder, options.tag, options.key, password, options.openssl)
    print(f"Signed {len(names)} files. Upload {SUMS} and {SIGNATURE} with them.")


if __name__ == "__main__":
    main()
