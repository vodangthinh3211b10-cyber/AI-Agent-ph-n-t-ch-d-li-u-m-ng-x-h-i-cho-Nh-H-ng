# HƯỚNG DẪN CÀI ĐẶT MÔI TRƯỜNG & DEMO CHẤM BÀI
## BigFood AI Social Analytics System v2.0 (C11 Pure HTTP + SQL Server 2025)

**Nhóm thực hiện (HUTECH):** Võ Đăng Thịnh (`2380602140`) • Trần Quang Huy (`2380611341`) • Võ Phú Thịnh (`2380602141`)  
**Giảng viên hướng dẫn:** ThS. Nguyễn Hữu Trung

---

## 1. CHẠY NHANH WEB BIGFOOD TRONG 30 GIÂY (KHÔNG CẦN CÀI MÔI TRƯỜNG)

> Dự án đã được biên dịch sẵn thành file thực thi `build/social_agent.exe` (~277 KB) kèm đầy đủ dữ liệu thực nghiệm trong thư mục `data/`, nên trên máy Windows mới **không cần cài đặt GCC, Node.js, Java hay SQL Server vẫn mở chạy được toàn bộ giao diện Web ngay lập tức**.

### Các bước thực hiện:
1. Giải nén thư mục dự án vào đường dẫn **không chứa dấu tiếng Việt** (ví dụ: `C:\bigfood-social-ai-agent`).
2. Nhấp đúp file **`start_bigfood.bat`** ngay ngoài thư mục gốc.
3. Máy chủ C11 tự khởi động ở cổng `8080` và tự mở trình duyệt tại:  
   **`http://127.0.0.1:8080`**

### Tài khoản đăng nhập dùng để chấm bài:
| Vai trò | Tên đăng nhập | Mật khẩu | Ghi chú kiểm tra |
|---|---|---|---|
| **Quản lý (Manager)** | `admin` | `admin123` | Toàn quyền Dashboard, AI Copilot, Bảng lương 5 phòng ban & Duyệt miễn phạt |
| **Bếp trưởng ca (Staff)** | `bep1` | `123456` | `U02 Trần Minh Đức` — Đang ở mức **0/100 Báo động đỏ**, áp **trần phạt 30%** (-6.000.000đ) |
| **Phục vụ Full-time** | `phucvu_ft` | `123456` | `U03 Lê Thu Hà` — 90/100 (An toàn), lương thực nhận 8.330.000đ |
| **Phục vụ Part-time** | `phucvu_pt` | `123456` | `U04 Phạm Gia Bảo` (30.000đ/giờ) — Đang có đánh giá `#72` chờ giải trình |
| **Vệ sinh & Vận hành** | `vanhanh1` | `123456` | `U07 Hoàng Văn Nam` — 70/100 (Cảnh cáo), bị trừ 700.000đ |

---

## 2. KỊCH BẢN 5 BƯỚC DEMO CHẤM ĐIỂM TRỰC TIẾP

1. **Tổng quan & KPI (`/`):** Kiểm tra 38 đánh giá thật (gồm 20 đánh giá thực tế từ beFood — Cháo Ếch Lion Sing), điểm sao TB `3.11★`, biểu đồ phân bố sao 1–5★.
2. **Luồng Phản hồi & AI Copilot (`Luồng Phản hồi`):** Xem kết quả sắp xếp **Merge Sort O(n log n)** đẩy các bài khẩn cấp (`#70` Priority `100.0`, `#93` beFood Priority `92.0`) lên đầu bảng; mở **Copilot Điều hành** ở góc phải để ra lệnh tiếng Việt tự nhiên.
3. **Thử nghiệm thêm đánh giá mới (`Gửi Đánh giá`):** Nhập thử 1 đánh giá 1★ (ví dụ *"Món ăn nguội và nhân viên phục vụ chậm"*), chọn bàn `B01` → hệ thống tự động phân loại đa phòng ban, tính điểm ưu tiên và trừ điểm/lương ngay lập tức.
4. **Bảng lương & Duyệt giải trình (`Điểm Tích Cực & Lương`):** Kiểm tra quỹ lương 8 nhân sự (`89.500.000đ` gộp → `-6.990.000đ` khấu trừ có áp **trần 30%** → `82.510.000đ` thực nhận) và thử bấm **Miễn phạt 1-click** để xem điểm/lương hoàn lại tức thì.
5. **Hộp thư Fanpage 2 chiều (`/fanpage`):** Xem giao diện quản trị Facebook Fanpage, Instagram Official, Telegram Bot và chế độ Auto-Reply.

---

## 3. CÀI ĐẶT & MỞ CƠ SỞ DỮ LIỆU SQL SERVER 2025 (`BigFoodDB`)

### Phần mềm cần tải (chính chủ Microsoft — miễn phí):
1. **Microsoft SQL Server 2025 Express** (hoặc SQL Server 2019 / 2022 bất kỳ):  
   https://www.microsoft.com/en-us/sql-server/sql-server-downloads
2. **SQL Server Management Studio (SSMS):**  
   https://learn.microsoft.com/en-us/ssms/download-sql-server-management-studio-ssms

### Cách nạp Database trên máy mới (chọn 1 trong 2 cách):
- **Cách 1 — Chạy 1 file `.sql` trong SSMS (nhanh nhất, 10 giây):**
  1. Mở **SSMS**, kết nối vào SQL Server trên máy bằng *Windows Authentication* (tích chọn **Trust server certificate** nếu hiện cảnh báo SSL).
  2. Mở file **`database\bigfood_full_dump_sql2025.sql`**.
  3. Bấm **Execute (F5)** → tự tạo database `BigFoodDB` cùng đủ 8 bảng (292 dòng), 3 Views và 1 Stored Procedure.
- **Cách 2 — Đồng bộ tự động 1-click:**
  - Nhấp đúp file **`sync_sql2025.bat`** ở thư mục gốc. Script tự động dò instance SQL Server đang chạy trên máy, đồng bộ dữ liệu mới nhất từ `data\*.csv` lên `BigFoodDB` và xuất lại file `.sql`.

### 4 câu lệnh SQL kiểm chứng nhanh trong SSMS:
```sql
USE BigFoodDB;
SELECT * FROM dbo.vw_BangLuongNhanVien ORDER BY positive_points ASC;
SELECT * FROM dbo.vw_ThongKeDanhGia;
SELECT * FROM dbo.vw_ChiTietPhatLuong ORDER BY log_id DESC;
EXEC dbo.sp_TinhLuongTheoNhanVien @UserId = N'U02';
```

---

## 4. BIÊN DỊCH LẠI MÃ NGUỒN C11 & CHẠY TEST E2E (TÙY CHỌN)

Chỉ cần cài thêm nếu giảng viên muốn tự biên dịch lại từ mã nguồn `src/*.c` hoặc chạy bộ test tự động:
1. **GCC C11 (MSYS2 / MinGW-w64):** https://www.msys2.org/ (hoặc WinLibs MinGW-w64)
   ```cmd
   gcc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude src/main.c src/collector.c src/sorter.c src/analyzer.c src/reporter.c src/hr_engine.c src/web_server.c -o build/social_agent.exe -lws2_32 -lwinhttp
   ```
2. **Python 3.8+ (chạy 16 ca kiểm thử E2E):** https://www.python.org/downloads/
   ```cmd
   python test_e2e_v2.py
   ```

---

## 5. XỬ LÝ NHANH CÁC LỖI THƯỜNG GẶP TRÊN MÁY MỚI
- **Windows SmartScreen cảnh báo khi bấm `start_bigfood.bat`:** Chọn **More info** → **Run anyway**.
- **Cổng `8080` đang bị phần mềm khác chiếm:** Mở Command Prompt trong thư mục dự án và chạy `.\build\social_agent.exe --port 8081`, sau đó vào `http://127.0.0.1:8081`.
- **SSMS báo lỗi chứng chỉ SSL khi đăng nhập:** Tích ô **Trust server certificate** trong hộp thoại Connect.
- **Lỗi không mở được file khi giải nén:** Đảm bảo thư mục dự án nằm ở đường dẫn ngắn, không dấu tiếng Việt (ví dụ `C:\bigfood-social-ai-agent`).
