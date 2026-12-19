#!/usr/bin/env python3
"""Native smoke test, with a temporary local HTTPS WebDAV server. No Koofr login."""
import http.server, ssl, threading, tempfile, subprocess, pathlib, shutil, urllib.parse as u, xml.etree.ElementTree as ET, os, shlex
project=pathlib.Path(__file__).resolve().parents[1]
class Dav(http.server.BaseHTTPRequestHandler):
    def log_message(self,*a): pass
    def path_for(self, url):
        p=u.unquote(u.urlsplit(url).path)
        assert p.startswith('/dav/') and '..' not in p.split('/')
        return self.server.root / p[5:].lstrip('/')
    def send(self,status,data=b''):
        self.send_response(status);self.send_header('Content-Length',str(len(data)));self.end_headers();self.wfile.write(data)
    def do_PROPFIND(self):
        self.rfile.read(int(self.headers.get('Content-Length','0')));p=self.path_for(self.path)
        if not p.exists():return self.send(404)
        root=ET.Element('{DAV:}multistatus'); children=[p]+(list(p.iterdir()) if p.is_dir() else [])
        for f in children:
            r=ET.SubElement(root,'{DAV:}response');href='/dav/'+u.quote(f.relative_to(self.server.root).as_posix(),safe='/');href=href.replace('/dav/.','/dav/');ET.SubElement(r,'{DAV:}href').text=href+('/' if f.is_dir() and not href.endswith('/') else '');ps=ET.SubElement(r,'{DAV:}propstat');prop=ET.SubElement(ps,'{DAV:}prop');rt=ET.SubElement(prop,'{DAV:}resourcetype');
            if f.is_dir():ET.SubElement(rt,'{DAV:}collection')
            else:ET.SubElement(prop,'{DAV:}getcontentlength').text=str(f.stat().st_size)
            if f.name=='ForkCloud':
                ET.SubElement(prop,'{DAV:}quota-available-bytes').text='1073741824'
                ET.SubElement(prop,'{DAV:}quota-used-bytes').text='7340032'
            if f.name=='resume.txt':
                ET.SubElement(prop,'{DAV:}getetag').text='"stable"'
            ET.SubElement(ps,'{DAV:}status').text='HTTP/1.1 200 OK'
        self.send(207,ET.tostring(root))
    def do_MKCOL(self):
        p=self.path_for(self.path)
        if p.exists():return self.send(405)
        p.mkdir();self.send(201)
    def do_PUT(self):
        p=self.path_for(self.path);data=self.rfile.read(int(self.headers['Content-Length']))
        if data==b'FAIL_PUT':return self.send(503)
        if data==b'BAD_STORE': data=b'BAD_BYTES'
        p.write_bytes(data);self.send(201)
    def do_GET(self):
        p=self.path_for(self.path)
        if p.name=='fail_download.cfg':return self.send(503)
        if p.name=='resume.txt':
            assert self.headers.get('If-Match')=='"stable"'
            if not self.headers.get('Range'):
                self.send_response(200);self.send_header('Content-Length','10');self.end_headers()
                self.wfile.write(b'0123');self.close_connection=True;return
            assert self.headers.get('Range')=='bytes=4-'
            self.send_response(206);self.send_header('Content-Length','6')
            self.send_header('Content-Range','bytes 4-9/10');self.end_headers()
            self.wfile.write(b'456789');return
        self.send(200,p.read_bytes()) if p.is_file() else self.send(404)
    def do_COPY(self):
        src=self.path_for(self.path);dest=self.path_for(self.headers['Destination'])
        assert self.headers.get('Overwrite')=='F'
        if not src.exists():return self.send(404)
        if dest.exists():return self.send(412)
        if src.is_dir():shutil.copytree(src,dest)
        else:shutil.copyfile(src,dest)
        self.send(201)
    def do_MOVE(self):
        p=self.path_for(self.path);d=self.path_for(self.headers['Destination'])
        if not p.exists():return self.send(404)
        if d.exists():return self.send(412)
        p.rename(d);self.send(201)
    def do_DELETE(self):
        p=self.path_for(self.path)
        if not p.exists():return self.send(404)
        if p.is_dir():shutil.rmtree(p)
        else:p.unlink()
        self.send(204)
with tempfile.TemporaryDirectory() as t:
    t=pathlib.Path(t);(t/'remote').mkdir();(t/'local').mkdir()
    subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1','-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost','-keyout',str(t/'key.pem'),'-out',str(t/'cert.pem')],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    srv=http.server.ThreadingHTTPServer(('127.0.0.1',0),Dav);srv.root=t/'remote';ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(t/'cert.pem',t/'key.pem');srv.socket=ctx.wrap_socket(srv.socket,server_side=True);threading.Thread(target=srv.serve_forever,daemon=True).start()
    flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','libcurl','libxml-2.0','minizip'],text=True))
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Wpedantic',str(project/'source/core.cpp'),str(project/'source/integrity.cpp'),str(project/'tests/integration.cpp'),'-lcrypto','-o',str(t/'test'),*flags],check=True)
    subprocess.run([str(t/'test'),str(t/'local'),f'https://localhost:{srv.server_port}/dav/',str(t/'cert.pem')],check=True)
    if os.getenv('FC_TEST_FONT'):
        sdl=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','sdl2'],text=True))
        sources=[str(project/('source/'+s+'.cpp')) for s in ('preferences','actions','app','core','images','integrity','ui','settings','vault')]
        subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Wpedantic','-DFC_TEST','-I'+str(project/'tests/mock'),
            *sources,str(project/'tests/ui.cpp'),'-o',str(t/'ui'),*flags,*sdl,'-lSDL2_ttf','-lcrypto','-lpng','-ljpeg'],check=True)
        subprocess.run([str(t/'ui'),str(t/'prefs'),f'https://localhost:{srv.server_port}/dav/',str(t/'cert.pem'),os.environ['FC_TEST_FONT']],check=True,cwd=project)
    srv.shutdown()
