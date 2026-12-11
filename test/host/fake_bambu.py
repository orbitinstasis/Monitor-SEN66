#!/usr/bin/env python3
"""Fake Bambu Lab cloud API for test/host (fork.10). Plain HTTP on localhost.

Written from the published shape of the API (as used by Home Assistant's
ha-bambulab and PrintSphere), independently of main/bambu.c. It also checks
the device's behaviour: the password may appear ONLY in a password sign-in
request, and every authenticated call must carry the token it was given.

  fake_bambu.py PORT LOGFILE
"""
import base64, json, sys
from http.server import BaseHTTPRequestHandler, HTTPServer

PORT, LOG = int(sys.argv[1]), sys.argv[2]
SECRET = 'pa"ss w0rd'      # the one password every test account uses


def jwt(payload):
    enc = lambda d: base64.urlsafe_b64encode(json.dumps(d).encode()).decode().rstrip('=')
    return enc({"alg": "RS256", "typ": "JWT"}) + '.' + enc(payload) + '.c2lnbmF0dXJl'


TOK_DIRECT = jwt({"uid": 1234567, "username": "u_1234567", "exp": 1999999999})
TOK_CODE = jwt({"uid": 2222222})                 # no "username": built from uid
TOK_TFA = jwt({"username": "u_3333333"})
TOK_OPAQUE = "opaque-token-without-dots-0123456789"  # needs the preference call
VALID = {TOK_DIRECT, TOK_CODE, TOK_TFA, TOK_OPAQUE}
DEVICES = {"message": "success", "code": None, "devices": [
    {"dev_id": "0938AB1C4F21", "name": "X2D", "online": True, "print_status": "RUNNING",
     "dev_model_name": "N6", "dev_product_name": "X2D", "dev_access_code": "12345678"},
    {"dev_id": "01P00A3B2C1D", "name": "P1S", "online": False, "print_status": "IDLE",
     "dev_model_name": "C12", "dev_product_name": "P1S", "dev_access_code": "87654321"}]}
log = open(LOG, 'w', buffering=1)


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, code, obj, headers=()):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(b)))
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(b)

    def check_secret(self, raw, allowed):
        if SECRET.encode() in raw or SECRET.replace('"', '\\"').encode() in raw:
            if not allowed:
                log.write('LEAK password sent to %s\n' % self.path)

    def bearer_ok(self):
        a = self.headers.get('Authorization', '')
        ok = a.startswith('Bearer ') and a[7:] in VALID
        if not ok:
            log.write('BADAUTH %s %r\n' % (self.path, a[:40]))
        return ok

    def do_GET(self):
        self.check_secret(str(self.headers).encode(), False)
        log.write('GET %s ua=%s\n' % (self.path, self.headers.get('User-Agent', '')))
        if self.path == '/v1/iot-service/api/user/bind':
            return self.reply(200, DEVICES) if self.bearer_ok() else self.reply(401, {"message": "unauthorized"})
        if self.path == '/v1/design-user-service/my/preference':
            return self.reply(200, {"uid": 7654321, "name": "x"}) if self.bearer_ok() else self.reply(401, {})
        self.reply(404, {})

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        try:
            d = json.loads(raw or b'{}')
        except ValueError:
            log.write('BADJSON %s %r\n' % (self.path, raw[:80]))
            return self.reply(400, {})
        pw_login = self.path == '/v1/user-service/user/login' and 'password' in d
        self.check_secret(raw + str(self.headers).encode(), pw_login)
        log.write('POST %s %s\n' % (self.path, ','.join(sorted(d))))
        if self.path == '/v1/user-service/user/login':
            acct = d.get('account', '')
            if 'password' in d:
                if d['password'] != SECRET:
                    return self.reply(400, {"code": 3, "message": "Incorrect password"})
                if acct == 'direct@x.com':
                    return self.reply(200, {"accessToken": TOK_DIRECT, "refreshToken": "r", "expiresIn": 7776000, "loginType": ""})
                if acct == 'opaque@x.com':
                    return self.reply(200, {"accessToken": TOK_OPAQUE, "refreshToken": "r", "expiresIn": 7776000})
                if acct == 'code@x.com':
                    return self.reply(200, {"accessToken": "", "loginType": "verifyCode"})
                if acct == 'tfa@x.com':
                    return self.reply(200, {"accessToken": "", "loginType": "tfa", "tfaKey": "KEY-123"})
                return self.reply(400, {"code": 2, "message": "Account not found"})
            if 'code' in d:
                if acct == 'code@x.com' and d['code'] == '123456':
                    return self.reply(200, {"accessToken": TOK_CODE, "refreshToken": "r", "expiresIn": 7776000})
                return self.reply(400, {"code": 2, "message": "Code incorrect"})
            return self.reply(400, {})
        if self.path == '/v1/user-service/user/sendemail/code':
            ok = d.get('type') == 'codeLogin' and d.get('email') == 'code@x.com'
            return self.reply(200 if ok else 400, {})
        if self.path == '/api/sign-in/tfa':
            if d.get('tfaKey') == 'KEY-123' and d.get('tfaCode') == '654321':
                return self.reply(200, {}, [('Set-Cookie', 'token=%s; Path=/; Secure; HttpOnly' % TOK_TFA)])
            return self.reply(400, {"message": "bad code"})
        self.reply(404, {})


HTTPServer(('127.0.0.1', PORT), H).serve_forever()
