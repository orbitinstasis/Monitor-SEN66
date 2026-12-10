#!/usr/bin/env python3
"""A fake TP-Link Tapo plug speaking KLAP v2, for testing main/tapo.c on a PC.

Written independently of the C code, following python-kasa's KlapTransportV2
and KlapEncryptionSession, so a shared misunderstanding is less likely (but
not impossible: both follow the same public description of the protocol).

Usage: fake_tapo_plug.py PORT EMAIL PASSWORD [--mode ok|tpap] [--expire N]
  --mode tpap  answers handshake1 with 403, like a plug on newer firmware.
  --expire N   forgets a session after N requests (the next one gets 403),
               like the owner's plug did now and then (fork.6 retry test).
"""
import hashlib, json, os, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs
from cryptography.hazmat.primitives import padding
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

PORT, EMAIL, PASSWORD = int(sys.argv[1]), sys.argv[2], sys.argv[3]
MODE = sys.argv[sys.argv.index('--mode') + 1] if '--mode' in sys.argv else 'ok'
EXPIRE = int(sys.argv[sys.argv.index('--expire') + 1]) if '--expire' in sys.argv else 0
stats = {'handshakes': 0, 'dropped': 0}
sha256 = lambda b: hashlib.sha256(b).digest()
sha1 = lambda b: hashlib.sha1(b).digest()
AUTH = sha256(sha1(EMAIL.encode()) + sha1(PASSWORD.encode()))
state = {'on': False}
sessions = {}  # cookie -> dict(local, remote, verified)

class Sess:
    def __init__(self, local, remote, auth):
        self.key = sha256(b'lsk' + local + remote + auth)[:16]
        full = sha256(b'iv' + local + remote + auth)
        self.iv = full[:12]
        self.seq = int.from_bytes(full[-4:], 'big', signed=True)
        self.sig = sha256(b'ldk' + local + remote + auth)[:28]
    def ivseq(self, seq):
        return self.iv + seq.to_bytes(4, 'big', signed=True)
    def decrypt(self, body, seq):
        sig, ct = body[:32], body[32:]
        assert sig == sha256(self.sig + seq.to_bytes(4, 'big', signed=True) + ct), 'bad request signature'
        d = Cipher(algorithms.AES(self.key), modes.CBC(self.ivseq(seq))).decryptor()
        u = padding.PKCS7(128).unpadder()
        return u.update(d.update(ct) + d.finalize()) + u.finalize()
    def encrypt(self, data, seq):
        p = padding.PKCS7(128).padder(); data = p.update(data) + p.finalize()
        e = Cipher(algorithms.AES(self.key), modes.CBC(self.ivseq(seq))).encryptor()
        ct = e.update(data) + e.finalize()
        return sha256(self.sig + seq.to_bytes(4, 'big', signed=True) + ct) + ct

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, code, body=b'', headers=()):
        self.send_response(code)
        for k, v in headers: self.send_header(k, v)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers(); self.wfile.write(body)
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        u = urlparse(self.path)
        cookie = (self.headers.get('Cookie') or '').replace('TP_SESSIONID=', '').strip()
        if u.path == '/app/handshake1':
            if MODE == 'tpap': return self.reply(403)
            if len(body) != 16: return self.reply(400)
            remote = os.urandom(16); sid = os.urandom(8).hex().upper(); stats['handshakes'] += 1
            print('handshake', stats['handshakes'], flush=True)
            sessions[sid] = {'local': body, 'remote': remote, 'ok': False}
            return self.reply(200, remote + sha256(body + remote + AUTH),
                              [('Set-Cookie', f'TP_SESSIONID={sid};TIMEOUT=86400')])
        s = sessions.get(cookie)
        if not s: return self.reply(403)
        if u.path == '/app/handshake2':
            if body != sha256(s['remote'] + s['local'] + AUTH): return self.reply(403)
            s['ok'] = True; s['sess'] = Sess(s['local'], s['remote'], AUTH)
            return self.reply(200)
        if u.path == '/app/request' and s['ok']:
            seq = int(parse_qs(u.query)['seq'][0])
            sess = s['sess']
            if seq != sess.seq + 1: return self.reply(400)
            sess.seq = seq
            req = json.loads(sess.decrypt(body, seq))
            s['n'] = s.get('n', 0) + 1
            if EXPIRE and s['n'] >= EXPIRE:   # serve this one, drop the session after it
                del sessions[cookie]; stats['dropped'] += 1
                print('dropped session; handshakes so far', stats['handshakes'], flush=True)
            if req['method'] == 'set_device_info':
                state['on'] = bool(req['params']['device_on']); res = {'error_code': 0}
            elif req['method'] == 'get_device_info':
                res = {'error_code': 0, 'result': {'device_id': 'X' * 40, 'model': 'P100',
                       'nickname': 'RmFu', 'device_on': state['on'], 'on_time': 12,
                       'default_states': {'type': 'last_states', 'state': {}}, 'ssid': 'aG9tZQ=='}}
            else:
                res = {'error_code': -1}
            return self.reply(200, sess.encrypt(json.dumps(res).encode(), seq))
        return self.reply(404)

srv = ThreadingHTTPServer(('127.0.0.1', PORT), H)
print('ready', flush=True)
srv.serve_forever()
