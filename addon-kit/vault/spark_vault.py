"""Talks to a Spark Vault server. Needs only Python 3.8 or newer. MIT license, see ../LICENSE."""

import hashlib
import hmac
import http.client
import json
import re
import ssl


class VaultError(Exception):
    """Why the vault did not do something. `status` is that of HTTP, or 0 without an answer."""

    def __init__(self, status, text):
        super().__init__(text)
        self.status = status


class SparkVault:
    """One user in one vault. Signs in again by itself when the server asks for it."""

    def __init__(self, server, fingerprint, user, password):
        host, _, port = server.partition(":")
        self._address = (host, int(port or 47820))
        self._fingerprint = re.sub(r"[^0-9a-f]", "", fingerprint.lower())
        if len(self._fingerprint) != 64:
            raise VaultError(0, "The fingerprint has 64 digits. Copy it from Server Info.")
        self._login = {"user": user, "password": password}
        self._token = None
        about = json.loads(self._send("POST", "/api/about", b"{}"))
        if about.get("program") != "SPARK3D PDM" or about.get("protocol") != 1:
            raise VaultError(0, "This is not a Spark Vault server that this program knows.")
        self.name = about["name"]
        self._sign_in()

    def ask(self, command, **request):
        """Sends a command and returns its answer."""
        return json.loads(self._send_signed_in("POST", "/api/" + command, json.dumps(request).encode()))

    def contents(self, content):
        """The bytes of a version or a production file."""
        data = self._send_signed_in("GET", "/content/" + content)
        if hashlib.sha256(data).hexdigest() != content:
            raise VaultError(0, "The file was damaged on the way.")
        return data

    def changes(self, after):
        """All changes after this number, and the number to go on with."""
        found = []
        while True:
            some = self.ask("changes", after=after, count=1000)
            found += some["changes"]
            if some["last"] == after:
                return found, after
            after = some["last"]

    def _sign_in(self):
        self._token = None
        self._token = json.loads(self._send("POST", "/api/sign-in", json.dumps(self._login).encode()))["token"]

    def _send_signed_in(self, method, target, body=b""):
        try:
            return self._send(method, target, body)
        except VaultError as problem:
            if problem.status != 401:
                raise
        self._sign_in()
        return self._send(method, target, body)

    def _send(self, method, target, body=b""):
        # The server makes its certificate itself, so nobody else vouches for it. The fingerprint does.
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE
        connection = http.client.HTTPSConnection(*self._address, context=context, timeout=60)
        try:
            connection.connect()
            shown = hashlib.sha256(connection.sock.getpeercert(binary_form=True)).hexdigest()
            if not hmac.compare_digest(shown, self._fingerprint):
                raise VaultError(0, "The server has another fingerprint. It may be a different one.")
            fields = {"Authorization": "Bearer " + self._token} if self._token else {}
            connection.request(method, target, body, fields)
            answer = connection.getresponse()
            data = answer.read()
        except OSError as problem:
            raise VaultError(0, "The server does not answer: " + str(problem)) from problem
        finally:
            connection.close()
        if answer.status != 200:
            try:
                text = json.loads(data)["error"]
            except (ValueError, KeyError):
                text = "The server could not do this."
            raise VaultError(answer.status, text)
        return data
