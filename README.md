# BigFood AI Social Analytics Agent v2.0.0

> **Đồ án chuyên ngành Công nghệ Thông tin**
> AI Agent phân tích dữ liệu mạng xã hội cho nhà hàng (C11 Pure HTTP)

---

## Tổng quan

**BigFood AI Agent** là hệ thống phân tích dữ liệu mạng xã hội cho nhà hàng viết hoàn toàn bằng **C11 thuần**, không phụ thuộc framework ngoài. Hệ thống bao gồm:

| Module | Chức năng |
|---|---|
| Dashboard Analytics | Phân tích cảm xúc, thống kê 3 kênh FB/Zalo/TikTok, Top 3 vấn đề |
| AI Department Router | Điều hướng yêu cầu tới 5 phòng ban nhà hàng |
| Fanpage Chat Portal | Nhắn tin trực tiếp với khách hàng như Facebook Messenger |
| Meta Webhook | Nhận tin nhắn thật từ Facebook Messenger qua ngrok |

---

## Kiến trúc hệ thống

```
┌─────────────────────────────────────────────────────────────────┐
│                     Trình duyệt (localhost)                       │
│  ┌────────────────────┐    ┌────────────────────────────────┐   │
│  │  Dashboard (/)      │    │  Fanpage Portal (/fanpage)      │   │
│  │  - KPI Analytics    │    │  - Multi-account chat UI        │   │
│  │  - AI Router        │    │  - Switch Facebook accounts     │   │
│  │  - Review Feed      │    │  - Send DMs to Fanpage          │   │
│  │  - Inbox Panel      │    │  - Staff reply interface        │   │
│  └────────────────────┘    └────────────────────────────────┘   │
└──────────────────┬────────────────────────┬─────────────────────┘
                   │ HTTP/JSON API           │ HTTP/JSON API
┌──────────────────▼────────────────────────▼─────────────────────┐
│               web_server.c (pure C HTTP server :8080)            │
│  GET /api/state  POST /api/reviews  POST /api/simulate           │
│  POST /api/route  POST /api/reviews/delete                       │
│  GET /api/fanpages  POST /api/fanpages                           │
│  GET /api/messages  POST /api/messages/send                      │
│  POST /api/messages/reply  GET|POST /webhook/facebook            │
└──┬──────────────┬──────────────┬──────────────┬─────────────────┘
   │              │              │              │
   ▼              ▼              ▼              ▼
collector.c    sorter.c      analyzer.c    reporter.c
(CSV I/O,     (Merge Sort,  (Sentiment,   (JSON report,
 LinkedList,   AI routing,   KPI calc,     CSV persist,
 Fanpage/Msg   Dept assign)  Top Issues)   API responses)
 management)
   │
   ▼
data/social_reviews.csv   data/fanpages.csv   data/messages.csv
```

---

## Cấu trúc thư mục

```
restaurant-social-ai-agent/
├── include/
│   ├── config.h          # Struct SocialPost, FanpageProfile, DirectMessage + hằng số
│   ├── collector.h       # API quản lý linked list + CSV persistence
│   ├── sorter.h          # AI sorting & department routing declarations
│   ├── analyzer.h        # Sentiment analysis & KPI computation
│   ├── reporter.h        # JSON/ASCII report generation
│   └── web_server.h      # HTTP server & ServerContext
├── src/
│   ├── main.c            # Entry point: khởi tạo, load data, start server
│   ├── collector.c       # Linked list management, CSV I/O, Fanpage & Message ops
│   ├── sorter.c          # AI categorization, Merge Sort priority, dept routing
│   ├── analyzer.c        # Sentiment scoring, KPI calculation, Top 3 issues
│   ├── reporter.c        # ASCII table, JSON report, API JSON builders
│   └── web_server.c      # HTTP server: request parsing, routing, all API handlers
├── web/
│   ├── index.html        # Dashboard chính (KPI + AI Router + Inbox + Review Feed)
│   └── fanpage.html      # Fanpage Chat Portal (Messenger-style UI)
├── data/
│   ├── social_reviews.csv    # Dữ liệu đánh giá (tự động lưu khi thêm mới)
│   ├── fanpages.csv          # Danh sách fanpage (tự tạo khi chạy lần đầu)
│   └── messages.csv          # Tin nhắn trực tiếp (tự tạo khi chạy lần đầu)
├── build/
│   ├── social_agent.exe      # Binary sau khi biên dịch
│   └── latest_report.json    # Báo cáo JSON mới nhất
├── .vscode/
│   ├── tasks.json        # Ctrl+Shift+B → build
│   └── launch.json       # F5 → run/debug
├── Makefile
├── start_bigfood.bat     # 1-click launcher (build + run + open browser)
├── test_e2e_v2.py        # Script kiểm thử E2E tự động (16 test cases)
└── README.md
```

---

## Hướng dẫn chạy

### Cách 1 — Nhấp đúp `start_bigfood.bat`
File bat tự động:
1. Build nếu chưa có `build/social_agent.exe`
2. Kiểm tra port 8080 đã có server chưa
3. Mở trình duyệt tại `http://127.0.0.1:8080`
4. Chạy server C11

### Cách 2 — VS Code
- **Ctrl+Shift+B** → Build
- **F5** → Run & Debug
- Mở trình duyệt: `http://127.0.0.1:8080`

### Cách 3 — Dòng lệnh thủ công
```bash
# Build
gcc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude \
    src/main.c src/collector.c src/sorter.c src/analyzer.c \
    src/reporter.c src/web_server.c \
    -o build/social_agent.exe -lws2_32 -lwinhttp

# Chạy
./build/social_agent.exe

# Kiểm thử E2E
python test_e2e_v2.py
```

### Phím tắt Desktop
- **Ctrl+Alt+B** → Mở Dashboard BigFood (shortcut đã tạo trên Desktop)

---

## API Endpoints

### Phase 1 — Analytics Core

| Method | Path | Mô tả |
|--------|------|-------|
| `GET` | `/` | Dashboard HTML |
| `GET` | `/api/state` | Toàn bộ trạng thái: KPI, reviews, departments, top issues |
| `POST` | `/api/reviews` | Thêm đánh giá mới (platform, star_rating, content, hashtags) |
| `POST` | `/api/simulate` | Giả lập đánh giá ngẫu nhiên mới |
| `POST` | `/api/route` | AI điều hướng: `{"query": "..."}` → department + reason |
| `POST` | `/api/reviews/delete` | Xóa đánh giá: `{"id": "N"}` |

### Phase 2 — Fanpage & Direct Messaging

| Method | Path | Mô tả |
|--------|------|-------|
| `GET` | `/fanpage` | Fanpage Chat Portal HTML |
| `GET` | `/api/fanpages` | Danh sách tất cả fanpage |
| `POST` | `/api/fanpages` | Tạo fanpage mới (page_name, platform, external_page_id, access_token) |
| `GET` | `/api/messages` | Danh sách tin nhắn (filter: ?fanpage_id=N&sender_id=X) |
| `POST` | `/api/messages/send` | Gửi tin nhắn từ khách → fanpage (fanpage_id, sender_id, sender_name, message_text, platform) |
| `POST` | `/api/messages/reply` | Nhân viên trả lời (fanpage_id, sender_id, message_text, sender_name, is_external_fb) |
| `GET` | `/webhook/facebook` | Xác thực Meta Webhook (hub.mode, hub.verify_token, hub.challenge) |
| `POST` | `/webhook/facebook` | Nhận sự kiện Meta Messenger (Webhook payload) |

---

## Thuật toán & Công thức

### Thuật toán chấm điểm cảm xúc (Sentiment Score)

```
raw_score = Σ(keyword_weight × occurrence_count)
  Positive keywords: "ngon", "tươi", "nhanh", "nhiệt tình"... → +2 đến +5
  Negative keywords: "nguội", "tóc", "sai hóa đơn", "bẩn"... → -5 đến -15

Điều chỉnh theo sao:
  star=1 → score -= 20
  star=2 → score -= 10
  star=4 → score += 10
  star=5 → score += 20

Phân loại:
  score > 0  → POSITIVE (Tích cực)
  score = 0  → NEUTRAL  (Trung lập)
  score < 0  → NEGATIVE (Tiêu cực) + is_complaint = 1
```

### Điểm ưu tiên xử lý (Priority Score)

```
priority = base_priority + star_penalty + complaint_bonus

base_priority = 20 + sentiment_magnitude × 0.5
star_penalty:
  star=1 → +80
  star=2 → +50
  star=3 → +20
  star=4 → +5
complaint_bonus = is_complaint × 15

Từ khóa khẩn cấp ("tóc", "dị vật", "nôn", "ngộ độc", "cháy") → +50 bổ sung
Priority = min(priority, 100.0) → thang 0-100
```

### Phân loại chủ đề (5 phòng ban)

| Phòng ban | Từ khóa chính | Ví dụ |
|---|---|---|
| Bếp & An toàn thực phẩm | nguội, tóc, dị vật, không tươi, cháy | "pizza bị nguội" |
| Phục vụ & CSKH | nhân viên, phục vụ, chậm, thô lỗ | "nhân viên thái độ" |
| Tài chính & Giá cả | hóa đơn, tính nhầm, giá cao, khuyến mãi | "sai hóa đơn" |
| Không gian & Vận hành | ồn, bẩn, nhà vệ sinh, điều hòa, chờ lâu | "nhà vệ sinh bẩn" |
| Đặt bàn, Giao hàng & Truyền thông | đặt bàn, giao hàng, địa chỉ, hashtag | "đặt bàn 6 người" |

### Merge Sort (Sắp xếp theo Priority)

Danh sách liên kết `SocialPost` được sắp xếp theo `priority_score` giảm dần bằng **Merge Sort đệ quy** (O(n log n)), đảm bảo đánh giá khẩn cấp nhất luôn hiển thị đầu tiên.

---

## Fanpage Chat — Hướng dẫn tích hợp Facebook thật

### Chạy local (không cần Facebook thật)
Hệ thống mô phỏng hoàn chỉnh — khách hàng vào `http://127.0.0.1:8080/fanpage`, chọn tài khoản giả (Khách 1/2/3...) và nhắn tin trực tiếp cho nhà hàng.

### Kết nối Facebook Messenger thật (qua ngrok)

1. **Tải ngrok**: https://ngrok.com/download
2. **Expose port 8080**:
   ```bash
   ngrok http 8080
   # → Nhận URL: https://abc123.ngrok.io
   ```
3. **Tạo Meta App** tại https://developers.facebook.com
   - Products → Messenger → Settings
   - Webhook URL: `https://abc123.ngrok.io/webhook/facebook`
   - Verify Token: `bigfood_verify_2026`
   - Subscribe events: `messages`, `messaging_postbacks`
4. **Lấy Page Access Token** từ Meta App → gán vào `data/fanpages.csv` hoặc `POST /api/fanpages`
5. Khi khách nhắn tin qua Facebook Messenger thật → nhận vào `GET /api/messages` và hiển thị trong Dashboard

---

## Dữ liệu mẫu

`data/social_reviews.csv` chứa 12 đánh giá đa dạng:
- **Facebook (6)**: pizza nguội, tóc trong đĩa salad, hóa đơn sai, không gian ồn ào, nhân viên nhanh nhẹn, pizza ngon
- **Zalo (3)**: sợi tóc, không gian đẹp, giao đúng giờ
- **TikTok (3)**: viral hashtag #BigFoodPizza, nguyên liệu tươi, check-in đẹp

---

## Yêu cầu hệ thống

| Thành phần | Phiên bản |
|---|---|
| GCC | ≥ 11 (MSYS2/MinGW-w64 khuyến nghị) |
| Windows | 10/11 (WinHTTP & Winsock2) |
| Python | ≥ 3.8 (chỉ cần cho test_e2e_v2.py) |
| Trình duyệt | Chrome/Firefox/Edge (hỗ trợ ES6+) |

---

## Kết quả kiểm thử

```
🎉 ALL 16 TESTS PASSED — BigFood v2.0.0 E2E verified!

Phase 1 — Core Analytics (5 tests):
  ✅ GET /         → 200 HTML Dashboard
  ✅ GET /api/state → 200 KPI + Reviews + Departments + TopIssues
  ✅ POST /api/reviews → 201 Created + dept routing
  ✅ POST /api/simulate → 201 random review
  ✅ POST /api/route → dept điều hướng AI

Phase 2 — Fanpage & Messaging (9 tests):
  ✅ GET /api/fanpages → 3 fanpage mặc định (FB/Zalo/TikTok)
  ✅ POST /api/fanpages → 201 tạo fanpage mới
  ✅ GET /api/messages → danh sách tin nhắn
  ✅ POST /api/messages/send → 201 + AI dept routing
  ✅ GET /api/messages?fanpage_id=1 → tin nhắn theo fanpage
  ✅ POST /api/messages/reply → 201 trả lời nhân viên
  ✅ GET /fanpage → 200 HTML Fanpage Chat Portal
  ✅ GET /webhook/facebook (verify challenge) → echo challenge
  ✅ POST /webhook/facebook (Meta event) → 200 EVENT_RECEIVED

Phase 1 Extended (2 tests):
  ✅ POST /api/reviews (star=99) → 400 Bad Request validation
  ✅ POST /api/reviews/delete → 200 xóa thành công
```

---

## Tác giả & Học phần

> Đồ án Công nghệ Thông tin — Chủ đề: **AI Agent phân tích mạng xã hội cho nhà hàng**
> Ngôn ngữ lõi: **C11 (gcc -std=c11 -Wall -Wextra -Werror -pedantic)**
> Phiên bản: **v2.0.0** — BigFood Restaurant AI System
