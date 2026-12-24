#!/usr/bin/env python3
"""E2E test for BigFood AI Agent v2.0.0 - Phase 2 (Fanpage & Direct Messaging)"""

import urllib.request, urllib.error, json, sys, time, subprocess, os, signal, threading

BASE = "http://127.0.0.1:8080"
PASS = 0
FAIL = 0
server_proc = None

RED   = "\033[31m"
GREEN = "\033[32m"
YELLOW= "\033[33m"
CYAN  = "\033[36m"
BOLD  = "\033[1m"
RESET = "\033[0m"

def ok(msg):  global PASS; PASS += 1; print(f"  {GREEN}✅ PASS{RESET} {msg}")
def fail(msg):global FAIL; FAIL += 1; print(f"  {RED}❌ FAIL{RESET} {msg}")
def header(title): print(f"\n{BOLD}{CYAN}{'='*60}{RESET}\n{BOLD} {title}{RESET}\n{BOLD}{CYAN}{'='*60}{RESET}")
def sub(title): print(f"\n{YELLOW}── {title}{RESET}")

def req(method, path, body=None, expect_status=None):
    url = BASE + path
    data = json.dumps(body).encode() if body else None
    headers = {"Content-Type": "application/json"} if data else {}
    r = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(r, timeout=5) as resp:
            raw = resp.read().decode("utf-8", errors="replace")
            status = resp.status
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", errors="replace")
        status = e.code
    if expect_status and status != expect_status:
        raise AssertionError(f"Expected HTTP {expect_status}, got {status}. Body: {raw[:200]}")
    try:
        return status, json.loads(raw)
    except Exception:
        return status, raw

# ─────────────────────────── PHASE 1 sanity ───────────────────────────
header("PHASE 1 — Core Analytics (sanity check)")

sub("1a. GET / → 200 HTML")
try:
    s, d = req("GET", "/")
    ok(f"GET / → {s}, HTML={isinstance(d,str) and '<html' in d.lower()}")
except Exception as e: fail(f"GET /: {e}")

sub("1b. GET /api/state → 200")
try:
    s, d = req("GET", "/api/state", expect_status=200)
    ok(f"GET /api/state → {s}, keys={list(d.keys())[:5] if isinstance(d,dict) else '?'}")
except Exception as e: fail(f"GET /api/state: {e}")

sub("1c. POST /api/reviews → 201")
try:
    s, d = req("POST", "/api/reviews", {"platform":"Facebook","star_rating":2,"content":"Món bị nguội","hashtags":"#tệ"}, expect_status=201)
    ok(f"POST /api/reviews → {s}, dept={d.get('target_dept','?') if isinstance(d,dict) else '?'}")
except Exception as e: fail(f"POST /api/reviews: {e}")

sub("1d. POST /api/simulate → 200/201")
try:
    s, d = req("POST", "/api/simulate", expect_status=None)
    if s in (200, 201): ok(f"POST /api/simulate → {s}")
    else: fail(f"POST /api/simulate → {s}")
except Exception as e: fail(f"POST /api/simulate: {e}")

sub("1e. POST /api/route → dept routing")
try:
    s, d = req("POST", "/api/route", {"query":"nhân viên phục vụ chậm"}, expect_status=200)
    dept = d.get("department","?") if isinstance(d,dict) else "?"
    ok(f"POST /api/route → {s}, dept='{dept}'")
except Exception as e: fail(f"POST /api/route: {e}")

# ─────────────────────────── PHASE 2 Fanpage ──────────────────────────
header("PHASE 2 — Fanpage & Direct Messaging")

sub("2a. GET /api/fanpages → list of fanpages")
fanpage_id = None
try:
    s, d = req("GET", "/api/fanpages", expect_status=200)
    items = d if isinstance(d, list) else d.get("fanpages", []) if isinstance(d, dict) else []
    if len(items) >= 1:
        fanpage_id = items[0].get("id")
        ok(f"GET /api/fanpages → {s}, count={len(items)}, first_id='{fanpage_id}'")
    else:
        fail(f"GET /api/fanpages returned empty list: {d}")
except Exception as e: fail(f"GET /api/fanpages: {e}")

sub("2b. POST /api/fanpages → create new fanpage")
try:
    s, d = req("POST", "/api/fanpages", {"page_name":"BigFood Test Page","platform":"Facebook","external_page_id":"999888777","access_token":""})
    if s in (200, 201): ok(f"POST /api/fanpages → {s}, name={d.get('name','?') if isinstance(d,dict) else '?'}")
    else: fail(f"POST /api/fanpages → {s}: {str(d)[:120]}")
except Exception as e: fail(f"POST /api/fanpages: {e}")

sub("2c. GET /api/messages (all)")
try:
    s, d = req("GET", "/api/messages", expect_status=200)
    items = d if isinstance(d, list) else d.get("messages", []) if isinstance(d, dict) else []
    ok(f"GET /api/messages → {s}, count={len(items)}")
except Exception as e: fail(f"GET /api/messages: {e}")

sub("2d. POST /api/messages/send → send inbound message")
msg_fanpage_id = fanpage_id or "1"
try:
    s, d = req("POST", "/api/messages/send", {
        "fanpage_id": msg_fanpage_id,
        "sender_id": "user_ext_001",
        "sender_name": "Nguyen Van Test",
        "message_text": "Nhân viên phục vụ hơi chậm, nhưng món ăn ngon",
        "platform": "Facebook"
    })
    if s in (200, 201):
        dept = d.get("auto_dept","?") if isinstance(d,dict) else "?"
        ok(f"POST /api/messages/send → {s}, auto_dept='{dept}'")
    else: fail(f"POST /api/messages/send → {s}: {str(d)[:120]}")
except Exception as e: fail(f"POST /api/messages/send: {e}")

sub("2e. GET /api/messages?fanpage_id=X → filtered messages")
try:
    s, d = req("GET", f"/api/messages?fanpage_id={msg_fanpage_id}", expect_status=200)
    items = d if isinstance(d, list) else d.get("messages", []) if isinstance(d, dict) else []
    ok(f"GET /api/messages?fanpage_id={msg_fanpage_id} → {s}, count={len(items)}")
except Exception as e: fail(f"GET /api/messages filtered: {e}")

sub("2f. POST /api/messages/reply → staff reply")
try:
    s, d = req("POST", "/api/messages/reply", {
        "fanpage_id": msg_fanpage_id,
        "sender_id": "user_ext_001",
        "message_text": "Xin lỗi vì sự bất tiện! Chúng tôi sẽ cải thiện ngay.",
        "sender_name": "BigFood Staff",
        "is_external_fb": 0
    })
    if s in (200, 201): ok(f"POST /api/messages/reply → {s}")
    else: fail(f"POST /api/messages/reply → {s}: {str(d)[:120]}")
except Exception as e: fail(f"POST /api/messages/reply: {e}")

sub("2g. GET /fanpage → fanpage portal HTML")
try:
    s, d = req("GET", "/fanpage")
    if s == 200 and isinstance(d, str) and "<html" in d.lower():
        ok(f"GET /fanpage → {s}, HTML page served ({'fanpage' in d.lower()})")
    else:
        fail(f"GET /fanpage → {s}: {str(d)[:100]}")
except Exception as e: fail(f"GET /fanpage: {e}")

sub("2h. GET /webhook/facebook → Meta webhook verify challenge")
try:
    s, d = req("GET", "/webhook/facebook?hub.mode=subscribe&hub.verify_token=bigfood_verify_2026&hub.challenge=ECHO_ME_12345")
    body = d if isinstance(d, str) else json.dumps(d)
    if "ECHO_ME_12345" in body:
        ok(f"GET /webhook/facebook → {s}, challenge echoed correctly")
    else:
        fail(f"GET /webhook/facebook → {s}, body='{body[:80]}'")
except Exception as e: fail(f"GET /webhook/facebook: {e}")

sub("2i. POST /webhook/facebook → Meta Messenger event handler")
fake_meta_event = {
    "object": "page",
    "entry": [{
        "id": "PAGE_ID_TEST",
        "time": int(time.time()),
        "messaging": [{
            "sender": {"id": "FB_USER_12345"},
            "recipient": {"id": "PAGE_ID_TEST"},
            "timestamp": int(time.time()),
            "message": {"mid": "MID_TEST_001", "text": "Chào nhà hàng! Tôi muốn đặt bàn cho 4 người"}
        }]
    }]
}
try:
    s, d = req("POST", "/webhook/facebook", fake_meta_event)
    body = d if isinstance(d, str) else json.dumps(d)
    if s == 200 and "EVENT_RECEIVED" in body:
        ok(f"POST /webhook/facebook → {s}, EVENT_RECEIVED")
    else:
        fail(f"POST /webhook/facebook → {s}: '{body[:100]}'")
except Exception as e: fail(f"POST /webhook/facebook: {e}")

# ─────────────────────────── PHASE 1 extended ─────────────────────────
header("PHASE 1 — Extended (validation & delete)")

sub("3a. POST /api/reviews validation → 400")
try:
    s, d = req("POST", "/api/reviews", {"platform":"Facebook","star_rating":99,"content":"x","hashtags":""})
    if s == 400: ok(f"POST /api/reviews invalid star → {s} Bad Request")
    else: fail(f"Expected 400, got {s}")
except Exception as e: fail(f"Validation test: {e}")

sub("3b. POST /api/reviews/delete → 200/204")
try:
    # get a real id from current state
    _s, _st = req("GET", "/api/state", expect_status=200)
    _reviews = _st.get("reviews", []) if isinstance(_st, dict) else []
    _del_id = str(_reviews[-1].get("id", 1)) if _reviews else "1"
    s, d = req("POST", "/api/reviews/delete", {"id": _del_id})
    if s in (200,204): ok(f"POST /api/reviews/delete id={_del_id} → {s}")
    else: fail(f"DELETE id={_del_id} → {s}: {str(d)[:80]}")
except Exception as e: fail(f"DELETE review: {e}")

# ─────────────────────────── Summary ──────────────────────────────────
header("TEST SUMMARY")
total = PASS + FAIL
print(f"\n  Total : {total}")
print(f"  {GREEN}Pass  : {PASS}{RESET}")
print(f"  {RED if FAIL else GREEN}Fail  : {FAIL}{RESET}")
print()
if FAIL == 0:
    print(f"  {BOLD}{GREEN}🎉 ALL {total} TESTS PASSED — BigFood v2.0.0 E2E verified!{RESET}")
else:
    print(f"  {BOLD}{RED}⚠️  {FAIL} test(s) failed — review output above.{RESET}")
sys.exit(0 if FAIL == 0 else 1)
