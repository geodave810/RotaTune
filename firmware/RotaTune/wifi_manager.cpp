// RotaTune Wi-Fi file manager (v0.20.0). See wifi_manager.h.
// v0.20.2: uploads are sent in 1 MB pieces. Each piece is its own request and
// is retried if it fails, so a pause in the card or the network no longer
// throws away a whole large file. The server appends each piece at its offset.
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "wifi_manager.h"

#if __has_include("wifi_credentials.h")
#include "wifi_credentials.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD ""
#endif
#ifndef WIFI_HOSTNAME
#define WIFI_HOSTNAME "rotatune"
#endif

static constexpr char SD_ROOT[] = "/sdcard";
static constexpr char LIBRARY_DIR[] = "/Music_Library";
static constexpr char PLAYLIST_DIR[] = "/Music_Library/Playlists";
static constexpr size_t WEB_PATH = 256;                // path as the web page sees it
static constexpr size_t FULL_PATH = WEB_PATH + 8;      // with "/sdcard" in front
static constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;
static constexpr size_t IO_BUFFER = 32 * 1024;         // upload / download buffer (PSRAM)

static WebServer *server = nullptr;
static WifiManagerState state = WFM_OFF;
static uint32_t connectStartMs = 0;
static char address[20] = "";
static char statusLine[96] = "";
static volatile uint32_t changeCount = 0;
static bool libraryChanged = false;
// v0.20.3: which library folders changed, so only those are updated.
static constexpr int MAX_CHANGED = 16;
static char changedLibraries[MAX_CHANGED][48];
static int changedCount = 0;
static bool changedOverflow = false;   // too many to list: treat every library as changed
static uint8_t *ioBuffer = nullptr;

// Upload in progress.
static FILE *uploadFile = nullptr;
static size_t uploadBuffered = 0;
static char uploadPath[FULL_PATH] = "";
static bool uploadFailed = false;
static uint32_t uploadCount = 0;
static long uploadOffset = 0;          // where this piece starts in the file
static long uploadExisting = -1;       // file size on the card when the offsets did not match
static size_t uploadPieceBytes = 0;
static uint32_t uploadPieceStartMs = 0, uploadLongestWriteMs = 0;

static void setStatus(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
  va_end(ap);
  ++changeCount;
  Serial.printf("[WIFI] %s\n", statusLine);
}

// ------------------------------------------------------------ paths
// Web paths start with '/', are relative to the SD card, and may not contain
// "..", backslashes or control characters.
static bool webPathOk(const char *p) {
  if (!p || p[0] != '/' || strlen(p) >= WEB_PATH) return false;
  for (const char *c = p; *c; ++c) if ((unsigned char)*c < 0x20 || *c == '\\') return false;
  const char *s = p;
  while ((s = strstr(s, "..")) != nullptr) {
    bool startOk = s == p || s[-1] == '/';
    bool endOk = s[2] == 0 || s[2] == '/';
    if (startOk && endOk) return false;
    s += 2;
  }
  return true;
}

static bool fullPath(const String &web, char *out) {
  if (!webPathOk(web.c_str())) return false;
  snprintf(out, FULL_PATH, "%s%s", SD_ROOT, web.c_str());
  size_t n = strlen(out);                                // no trailing '/', except the root
  while (n > strlen(SD_ROOT) + 1 && out[n - 1] == '/') out[--n] = 0;
  return true;
}

static bool startsWith(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

// A change under Music_Library (other than playlists) needs a library rescan.
static void noteChange(const char *full) {
  const char *web = full + strlen(SD_ROOT);
  if (!startsWith(web, LIBRARY_DIR) || startsWith(web, PLAYLIST_DIR)) return;
  libraryChanged = true;
  const char *lib = web + strlen(LIBRARY_DIR);
  if (*lib != '/') { changedOverflow = true; return; }   // Music_Library itself
  ++lib;
  char name[48];
  size_t n = strcspn(lib, "/");
  if (n == 0 || n >= sizeof(name)) { changedOverflow = true; return; }
  memcpy(name, lib, n); name[n] = 0;
  for (int i = 0; i < changedCount; ++i) if (!strcasecmp(changedLibraries[i], name)) return;
  if (changedCount < MAX_CHANGED) strlcpy(changedLibraries[changedCount++], name, sizeof(changedLibraries[0]));
  else changedOverflow = true;
}

static void cleanFileName(char *name) {                // characters FAT does not allow
  for (char *c = name; *c; ++c)
    if (strchr("<>:\"|?*", *c) || (unsigned char)*c < 0x20) *c = '_';
}

static bool makeDirs(const char *full) {                // like mkdir -p
  char tmp[FULL_PATH];
  strlcpy(tmp, full, sizeof(tmp));
  for (char *p = tmp + strlen(SD_ROOT) + 1; *p; ++p) {
    if (*p != '/') continue;
    *p = 0;
    mkdir(tmp, 0775);
    *p = '/';
  }
  struct stat st;
  if (stat(tmp, &st) == 0) return S_ISDIR(st.st_mode);
  return mkdir(tmp, 0775) == 0;
}

static bool removeTree(const char *full, int depth = 0) {
  struct stat st;
  if (stat(full, &st) != 0) return false;
  if (!S_ISDIR(st.st_mode)) return unlink(full) == 0;
  if (depth > 12) return false;
  DIR *d = opendir(full);
  if (!d) return false;
  struct dirent *e;
  bool ok = true;
  char child[FULL_PATH];
  while ((e = readdir(d)) != nullptr) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if ((size_t)snprintf(child, sizeof(child), "%s/%s", full, e->d_name) >= sizeof(child)) { ok = false; continue; }
    if (!removeTree(child, depth + 1)) ok = false;
  }
  closedir(d);
  return rmdir(full) == 0 && ok;
}

// ------------------------------------------------------------ responses
static void sendText(int code, const char *text) { server->send(code, "text/plain", text); }

static void appendJsonString(String &out, const char *s) {
  out += '"';
  for (; *s; ++s) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
    else out += (char)c;
  }
  out += '"';
}

static void handleList() {
  char full[FULL_PATH];
  if (!fullPath(server->arg("path"), full)) { sendText(400, "Bad path"); return; }
  DIR *d = opendir(full);
  if (!d) { sendText(404, "Folder not found"); return; }
  server->setContentLength(CONTENT_LENGTH_UNKNOWN);
  server->send(200, "application/json", "");
  String chunk = "[";
  bool first = true;
  struct dirent *e;
  char child[FULL_PATH];
  while ((e = readdir(d)) != nullptr) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    bool isDir = e->d_type == DT_DIR;
    long long size = 0;
    if (!isDir && (size_t)snprintf(child, sizeof(child), "%s/%s", full, e->d_name) < sizeof(child)) {
      struct stat st;
      if (stat(child, &st) == 0) { size = st.st_size; isDir = S_ISDIR(st.st_mode); }
    }
    if (!first) chunk += ',';
    first = false;
    chunk += "{\"n\":";
    appendJsonString(chunk, e->d_name);
    chunk += isDir ? ",\"d\":1" : ",\"d\":0";
    chunk += ",\"s\":";
    chunk += String((double)size, 0);
    chunk += '}';
    if (chunk.length() > 2048) { server->sendContent(chunk); chunk = ""; }
  }
  closedir(d);
  chunk += ']';
  server->sendContent(chunk);
  server->sendContent("");
}

static void handleDownload() {
  char full[FULL_PATH];
  if (!fullPath(server->arg("path"), full)) { sendText(400, "Bad path"); return; }
  FILE *f = fopen(full, "rb");
  if (!f) { sendText(404, "File not found"); return; }
  struct stat st;
  fstat(fileno(f), &st);
  const char *name = strrchr(full, '/');
  name = name ? name + 1 : full;
  String disposition = String("attachment; filename=\"") + name + "\"";
  server->sendHeader("Content-Disposition", disposition);
  server->setContentLength((size_t)st.st_size);
  server->send(200, "application/octet-stream", "");
  size_t n;
  while ((n = fread(ioBuffer, 1, IO_BUFFER, f)) > 0) {
    if (server->client().write(ioBuffer, n) != n) break;     // browser gave up
  }
  fclose(f);
  setStatus("Sent %s", name);
}

static void handleMkdir() {
  char full[FULL_PATH];
  if (!fullPath(server->arg("path"), full)) { sendText(400, "Bad path"); return; }
  if (!makeDirs(full)) { sendText(500, "Could not create the folder"); return; }
  noteChange(full);
  setStatus("New folder %s", strrchr(full, '/') + 1);
  sendText(200, "OK");
}

static void handleDelete() {
  char full[FULL_PATH];
  if (!fullPath(server->arg("path"), full)) { sendText(400, "Bad path"); return; }
  const char *web = full + strlen(SD_ROOT);
  if (!strcmp(web, "/") || !strcmp(web, LIBRARY_DIR) || !strcmp(web, PLAYLIST_DIR)) {
    sendText(403, "This folder can't be deleted"); return;
  }
  bool ok = removeTree(full);
  noteChange(full);
  setStatus("%s %s", ok ? "Deleted" : "Could not fully delete", strrchr(full, '/') + 1);
  sendText(ok ? 200 : 500, ok ? "OK" : "Some files could not be deleted");
}

static void handleRename() {
  char from[FULL_PATH], to[FULL_PATH];
  if (!fullPath(server->arg("from"), from) || !fullPath(server->arg("to"), to)) { sendText(400, "Bad path"); return; }
  char *toName = strrchr(to, '/') + 1;
  cleanFileName(toName);
  struct stat st;
  if (stat(to, &st) == 0) { sendText(409, "That name is already used"); return; }
  if (rename(from, to) != 0) { sendText(500, "Could not rename"); return; }
  noteChange(from);
  noteChange(to);
  setStatus("Renamed to %s", toName);
  sendText(200, "OK");
}

static void flushUpload() {
  if (uploadFile && uploadBuffered) {
    uint32_t t0 = millis();
    if (fwrite(ioBuffer, 1, uploadBuffered, uploadFile) != uploadBuffered) uploadFailed = true;
    uint32_t dt = millis() - t0;
    if (dt > uploadLongestWriteMs) uploadLongestWriteMs = dt;
  }
  uploadBuffered = 0;
}

static void handleUploadData() {
  HTTPUpload &up = server->upload();
  if (up.status == UPLOAD_FILE_START) {
    uploadFailed = false;
    uploadBuffered = 0;
    uploadExisting = -1;
    uploadPieceBytes = 0;
    uploadLongestWriteMs = 0;
    uploadPieceStartMs = millis();
    uploadOffset = server->hasArg("offset") ? server->arg("offset").toInt() : 0;
    char dir[FULL_PATH];
    char name[128];
    strlcpy(name, up.filename.c_str(), sizeof(name));
    char *base = strrchr(name, '/');                   // only the file's own name
    base = base ? base + 1 : name;
    cleanFileName(base);
    if (!base[0] || uploadOffset < 0 || !fullPath(server->arg("dir"), dir) || !makeDirs(dir) ||
        (size_t)snprintf(uploadPath, sizeof(uploadPath), "%s/%s", dir, base) >= sizeof(uploadPath)) {
      uploadFailed = true;
      uploadFile = nullptr;
      return;
    }
    if (uploadOffset == 0) {
      uploadFile = fopen(uploadPath, "wb");
      ++uploadCount;
    } else {                                           // a later piece: append, if the sizes agree
      struct stat st;
      long have = stat(uploadPath, &st) == 0 ? (long)st.st_size : 0;
      if (have != uploadOffset) {
        uploadExisting = have;                         // tell the page where to carry on from
        uploadFile = nullptr;
        return;
      }
      uploadFile = fopen(uploadPath, "ab");
    }
    if (!uploadFile) uploadFailed = true;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!uploadFile || uploadFailed) return;
    size_t n = up.currentSize;
    if (uploadBuffered + n > IO_BUFFER) flushUpload();
    memcpy(ioBuffer + uploadBuffered, up.buf, n);
    uploadBuffered += n;
    uploadPieceBytes += n;
  } else if (up.status == UPLOAD_FILE_END) {
    if (!uploadFile) return;
    flushUpload();
    fclose(uploadFile);
    uploadFile = nullptr;
    if (uploadFailed) return;                          // the page retries this piece
    noteChange(uploadPath);
    long total = uploadOffset + (long)uploadPieceBytes;
    setStatus("Receiving %s: %.1f MB", strrchr(uploadPath, '/') + 1, total / 1048576.0);
    uint32_t ms = millis() - uploadPieceStartMs;
    if (ms > 4000 || uploadLongestWriteMs > 1000)
      Serial.printf("[WIFI] Slow piece: %u KB in %lu ms (longest card write %lu ms)\n",
                    (unsigned)(uploadPieceBytes / 1024), (unsigned long)ms, (unsigned long)uploadLongestWriteMs);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    // Keep what is already on the card: the page sends this piece again.
    if (uploadFile) { fclose(uploadFile); uploadFile = nullptr; }
    uploadFailed = true;
    Serial.printf("[WIFI] Piece stopped after %u KB at offset %ld, %lu ms (longest card write %lu ms, internal RAM free %u)\n",
                  (unsigned)(uploadPieceBytes / 1024), uploadOffset, (unsigned long)(millis() - uploadPieceStartMs),
                  (unsigned long)uploadLongestWriteMs, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    setStatus("Upload interrupted, retrying...");
  }
}

static void handleUploadDone() {
  if (uploadExisting >= 0) {                           // offsets did not match: report the real size
    server->send(409, "text/plain", String(uploadExisting));
    return;
  }
  if (uploadFailed) { sendText(500, "Upload failed (is the card full?)"); return; }
  struct stat st;
  long size = stat(uploadPath, &st) == 0 ? (long)st.st_size : 0;
  server->send(200, "text/plain", String(size));
}

static void handleInfo() {
  String json = "{\"host\":";
  appendJsonString(json, WIFI_HOSTNAME);
  json += ",\"changed\":";
  json += libraryChanged ? "true" : "false";
  json += "}";
  server->send(200, "application/json", json);
}

// ------------------------------------------------------------ the page
static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>RotaTune files</title>
<style>
:root{--bg:#0b1118;--panel:#131c26;--line:#24313f;--text:#e6edf3;--dim:#8b9bab;--acc:#2997f0;--ok:#20d6b0;--bad:#ff6b6b}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:15px system-ui,-apple-system,Segoe UI,sans-serif}
header{padding:16px 20px;border-bottom:1px solid var(--line);display:flex;gap:12px;align-items:center;flex-wrap:wrap}
h1{font-size:18px;margin:0 12px 0 0}h1 span{color:var(--ok)}
button,.btn{background:#1d2a38;color:var(--text);border:1px solid var(--line);border-radius:8px;padding:7px 12px;font:inherit;cursor:pointer}
button:hover{border-color:var(--acc)}button.primary{background:var(--acc);border-color:var(--acc);color:#fff}
main{padding:12px 20px 40px;max-width:1000px}
#crumbs{margin:6px 0 12px;color:var(--dim)}#crumbs a{color:var(--acc);text-decoration:none;cursor:pointer}
table{width:100%;border-collapse:collapse;background:var(--panel);border:1px solid var(--line);border-radius:10px;overflow:hidden}
td{padding:8px 10px;border-top:1px solid var(--line)}tr:first-child td{border-top:0}
td.name{word-break:break-word}td.name a{color:var(--text);text-decoration:none;cursor:pointer}td.name a.dir{color:#9fd0ff;font-weight:600}
td.size{color:var(--dim);white-space:nowrap;text-align:right;width:90px}td.act{white-space:nowrap;text-align:right;width:1%}
td.act button{padding:4px 8px;font-size:13px;margin-left:4px}
#drop{margin:12px 0;padding:18px;border:2px dashed var(--line);border-radius:10px;text-align:center;color:var(--dim)}
#drop.over{border-color:var(--acc);color:var(--text)}
#prog{display:none;margin:12px 0;background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:12px}
#bar{height:10px;background:#263342;border-radius:5px;overflow:hidden;margin-top:8px}#bar div{height:100%;width:0;background:var(--acc)}
#msg{color:var(--ok);margin-left:auto}#msg.bad{color:var(--bad)}
.note{color:var(--dim);font-size:13px;margin-top:14px}
</style></head><body>
<header><h1>Rota<span>Tune</span> files</h1>
<button class="primary" onclick="pick(false)">Upload files</button>
<button onclick="pick(true)">Upload folder</button>
<button onclick="newFolder()">New folder</button>
<span id="msg"></span>
<input id="files" type="file" multiple hidden><input id="folder" type="file" webkitdirectory hidden></header>
<main><div id="crumbs"></div>
<div id="drop">Drop files or folders here to upload them into this folder</div>
<div id="prog"><span id="ptext"></span><div id="bar"><div></div></div></div>
<table id="list"></table>
<p class="note">Music goes in a folder inside <b>Music_Library</b> (each folder there is a library). When you press STOP on the player, it updates the libraries where music was added, removed or renamed.</p>
</main>
<script>
let cur='/Music_Library';
const $=id=>document.getElementById(id);
const enc=encodeURIComponent;
function msg(t,bad){const m=$('msg');m.textContent=t;m.className=bad?'bad':'';}
function join(a,b){return (a=='/'?'':a)+'/'+b;}
function size(n){if(n<1024)return n+' B';if(n<1048576)return (n/1024).toFixed(0)+' KB';return (n/1048576).toFixed(1)+' MB';}
async function load(p){
  const r=await fetch('/api/list?path='+enc(p));
  if(!r.ok){msg(await r.text(),true);if(p!='/')load('/');return;}
  cur=p;const items=await r.json();
  items.sort((a,b)=>b.d-a.d||a.n.localeCompare(b.n,undefined,{numeric:true,sensitivity:'base'}));
  let c='<a onclick="load(\'/\')">SD card</a>',acc='';
  for(const part of p.split('/').filter(x=>x)){acc+='/'+part;c+=' / <a data-p="'+esc(acc)+'" onclick="load(this.dataset.p)">'+esc(part)+'</a>';}
  $('crumbs').innerHTML=c;
  let h='';
  if(p!='/'){const up=p.substring(0,p.lastIndexOf('/'))||'/';h+='<tr><td class="name"><a class="dir" data-p="'+esc(up)+'" onclick="load(this.dataset.p)">.. (up)</a></td><td></td><td></td></tr>';}
  for(const it of items){
    const fp=join(p,it.n);
    h+='<tr><td class="name">'+(it.d?'<a class="dir" data-p="'+esc(fp)+'" onclick="load(this.dataset.p)">'+esc(it.n)+'/</a>':'<a href="/api/download?path='+enc(fp)+'">'+esc(it.n)+'</a>')+'</td>'+
       '<td class="size">'+(it.d?'':size(it.s))+'</td><td class="act">'+
       '<button data-p="'+esc(fp)+'" onclick="ren(this.dataset.p)">Rename</button>'+
       '<button data-p="'+esc(fp)+'" data-d="'+it.d+'" onclick="del(this.dataset.p,this.dataset.d==1)">Delete</button></td></tr>';
  }
  if(!items.length)h+='<tr><td class="name" style="color:var(--dim)">(empty folder)</td><td></td><td></td></tr>';
  $('list').innerHTML=h;
}
function esc(s){return s.replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
async function post(url){const r=await fetch(url,{method:'POST'});const t=await r.text();if(!r.ok)throw new Error(t);return t;}
async function newFolder(){const n=prompt('New folder name');if(!n)return;
  try{await post('/api/mkdir?path='+enc(join(cur,n)));msg('Folder created');load(cur);}catch(e){msg(e.message,true);}}
async function ren(p){const old=p.substring(p.lastIndexOf('/')+1);const n=prompt('New name',old);if(!n||n==old)return;
  const dir=p.substring(0,p.lastIndexOf('/'))||'/';
  try{await post('/api/rename?from='+enc(p)+'&to='+enc(join(dir,n)));msg('Renamed');load(cur);}catch(e){msg(e.message,true);}}
async function del(p,isDir){const n=p.substring(p.lastIndexOf('/')+1);
  if(!confirm(isDir?'Delete the folder "'+n+'" and everything in it?':'Delete "'+n+'"?'))return;
  try{await post('/api/delete?path='+enc(p));msg('Deleted');load(cur);}catch(e){msg(e.message,true);}}
function pick(folder){$(folder?'folder':'files').click();}
$('files').onchange=e=>{upload([...e.target.files].map(f=>({f,rel:f.name})));e.target.value='';};
$('folder').onchange=e=>{upload([...e.target.files].map(f=>({f,rel:f.webkitRelativePath||f.name})));e.target.value='';};
const PIECE=1048576;
function sendPiece(item,dir,name,offset,blob,onprog){
  return new Promise((res,rej)=>{
    const fd=new FormData();fd.append('file',blob,name);
    const x=new XMLHttpRequest();x.open('POST','/api/upload?dir='+enc(dir)+'&offset='+offset);
    x.timeout=60000;
    x.upload.onprogress=e=>onprog(e.loaded);
    x.onload=()=>res({status:x.status,text:x.responseText});
    x.onerror=()=>res({status:0,text:'Connection lost'});
    x.ontimeout=()=>res({status:0,text:'Timed out'});
    x.send(fd);});
}
async function sendOne(item,base,done,total,totalBytes,doneBytes){
  const rel=item.rel,slash=rel.lastIndexOf('/');
  const dir=slash>0?join(base,rel.substring(0,slash)):base,name=rel.substring(slash+1),f=item.f;
  let offset=0,tries=0;
  do{
    const blob=f.slice(offset,Math.min(offset+PIECE,f.size));
    const r=await sendPiece(item,dir,name,offset,blob,loaded=>{
      const b=doneBytes+offset+loaded;$('bar').firstChild.style.width=(100*b/totalBytes).toFixed(1)+'%';
      $('ptext').textContent='Uploading '+(done+1)+' of '+total+': '+rel+' ('+size(offset+loaded)+' of '+size(f.size)+')'+(tries?'  - retry '+tries:'');});
    if(r.status==200){offset+=blob.size;tries=0;continue;}
    if(r.status==409){offset=parseInt(r.text)||0;if(offset>f.size)offset=0;tries++;}   // carry on where the card is
    else tries++;
    if(tries>5)throw new Error(name+': '+(r.text||'upload failed'));
    await new Promise(w=>setTimeout(w,1000*tries));
  }while(offset<f.size);
}
async function upload(items){
  if(!items.length)return;const base=cur;let bytes=0;for(const i of items)bytes+=i.f.size;
  $('prog').style.display='block';let doneBytes=0,t0=Date.now();
  try{for(let i=0;i<items.length;i++){await sendOne(items[i],base,i,items.length,bytes||1,doneBytes);doneBytes+=items[i].f.size;}
    const s=(Date.now()-t0)/1000;msg('Uploaded '+items.length+' file(s), '+size(bytes)+' in '+s.toFixed(0)+' s');}
  catch(e){msg(e.message,true);}
  $('prog').style.display='none';load(cur);
}
// drag and drop, including folders
const drop=$('drop');
['dragenter','dragover'].forEach(t=>drop.addEventListener(t,e=>{e.preventDefault();drop.classList.add('over');}));
['dragleave','drop'].forEach(t=>drop.addEventListener(t,e=>{e.preventDefault();drop.classList.remove('over');}));
drop.addEventListener('drop',async e=>{
  const out=[];const entries=[...e.dataTransfer.items].map(i=>i.webkitGetAsEntry&&i.webkitGetAsEntry()).filter(x=>x);
  async function walk(en,prefix){
    if(en.isFile){await new Promise(r=>en.file(f=>{out.push({f,rel:prefix+f.name});r();},r));}
    else if(en.isDirectory){const rd=en.createReader();let batch;
      do{batch=await new Promise(r=>rd.readEntries(r,()=>r([])));for(const c of batch)await walk(c,prefix+en.name+'/');}while(batch.length);}
  }
  if(entries.length){for(const en of entries)await walk(en,'');}else{for(const f of e.dataTransfer.files)out.push({f,rel:f.name});}
  upload(out);
});
load(cur);
</script></body></html>)HTML";

static void handleRoot() { server->send(200, "text/html", PAGE); }

// ------------------------------------------------------------ public
bool wifiManagerConfigured() { return WIFI_SSID[0] != 0; }

void wifiManagerStart() {
  if (state != WFM_OFF) return;
  libraryChanged = false;
  changedCount = 0;
  changedOverflow = false;
  uploadCount = 0;
  address[0] = 0;
  if (!wifiManagerConfigured()) {
    state = WFM_FAILED;
    setStatus("Wi-Fi not set up: add wifi_credentials.h");
    return;
  }
  if (!ioBuffer) ioBuffer = (uint8_t *)heap_caps_malloc(IO_BUFFER, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!ioBuffer) { state = WFM_FAILED; setStatus("Not enough memory"); return; }
  Serial.printf("[WIFI] Internal RAM free before Wi-Fi: %u bytes (largest block %u)\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(WIFI_HOSTNAME);
  WiFi.setSleep(false);                                // faster transfers while it's on
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  connectStartMs = millis();
  state = WFM_CONNECTING;
  setStatus("Connecting to %s...", WIFI_SSID);
}

static void startServer() {
  if (!server) server = new WebServer(80);
  server->on("/", HTTP_GET, handleRoot);
  server->on("/api/list", HTTP_GET, handleList);
  server->on("/api/download", HTTP_GET, handleDownload);
  server->on("/api/mkdir", HTTP_POST, handleMkdir);
  server->on("/api/delete", HTTP_POST, handleDelete);
  server->on("/api/rename", HTTP_POST, handleRename);
  server->on("/api/info", HTTP_GET, handleInfo);
  server->on("/api/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server->onNotFound([]() { sendText(404, "Not found"); });
  server->begin();
  if (MDNS.begin(WIFI_HOSTNAME)) MDNS.addService("http", "tcp", 80);
}

void wifiManagerLoop() {
  if (state == WFM_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) {
      strlcpy(address, WiFi.localIP().toString().c_str(), sizeof(address));
      startServer();
      state = WFM_READY;
      setStatus("Ready");
      Serial.printf("[WIFI] Open http://%s.local or http://%s  (internal RAM free: %u)\n",
                    WIFI_HOSTNAME, address, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    } else if (millis() - connectStartMs > CONNECT_TIMEOUT_MS) {
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      state = WFM_FAILED;
      setStatus("Could not join %s", WIFI_SSID);
    }
    return;
  }
  if (state == WFM_READY && server) {
    server->handleClient();
    if (WiFi.status() != WL_CONNECTED && address[0]) {
      address[0] = 0;
      setStatus("Wi-Fi connection lost, reconnecting...");
    } else if (WiFi.status() == WL_CONNECTED && !address[0]) {
      strlcpy(address, WiFi.localIP().toString().c_str(), sizeof(address));
      setStatus("Ready");
    }
  }
}

void wifiManagerStop() {
  if (state == WFM_OFF) return;
  if (uploadFile) { fclose(uploadFile); uploadFile = nullptr; }
  if (server) { server->stop(); delete server; server = nullptr; }
  MDNS.end();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  state = WFM_OFF;
  address[0] = 0;
  setStatus("Off");
  Serial.printf("[WIFI] Internal RAM free after Wi-Fi off: %u bytes\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

WifiManagerState wifiManagerState() { return state; }
const char *wifiManagerNetworkName() { return WIFI_SSID; }
const char *wifiManagerAddress() { return address; }
const char *wifiManagerStatusLine() { return statusLine; }
uint32_t wifiManagerChangeCount() { return changeCount; }
bool wifiManagerLibraryChanged() { return libraryChanged; }
bool wifiManagerFolderChanged(const char *libraryFolder) {
  if (!libraryChanged) return false;
  if (changedOverflow) return true;
  for (int i = 0; i < changedCount; ++i) if (!strcasecmp(changedLibraries[i], libraryFolder)) return true;
  return false;
}

// ------------------------------------------------- v0.23.0: station only
// v0.25.0: shared by the weather and the internet radio. Each user calls
// wifiStationBegin() once and wifiStationEnd() once; Wi-Fi goes off when the
// last one ends. Both may run at the same time (they are separate tasks).
static volatile int stationUsers = 0;

static SemaphoreHandle_t stationLock() {        // held while Wi-Fi is switched on or off
  static SemaphoreHandle_t lock = xSemaphoreCreateMutex();   // made once, on first use
  return lock;
}

bool wifiStationBegin() {
  if (!wifiManagerConfigured()) return false;
  xSemaphoreTake(stationLock(), portMAX_DELAY);
  if (stationUsers++ == 0) {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(WIFI_HOSTNAME);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
  xSemaphoreGive(stationLock());
  return true;
}

bool wifiStationConnected() { return WiFi.status() == WL_CONNECTED; }

void wifiStationEnd() {
  xSemaphoreTake(stationLock(), portMAX_DELAY);
  if (stationUsers > 0 && --stationUsers == 0) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  xSemaphoreGive(stationLock());
}

int wifiStationUsers() { return stationUsers; }
