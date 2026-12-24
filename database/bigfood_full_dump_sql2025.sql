-- ============================================================================
-- BigFood Social AI Analytics System - Microsoft SQL Server 2025 (17.x) Schema
-- Instance: .\SQLEXPRESS02 | Database: BigFoodDB
-- ============================================================================

IF DB_ID(N'BigFoodDB') IS NULL
BEGIN
    CREATE DATABASE [BigFoodDB];
END
GO

USE [BigFoodDB];
GO

-- Drop views & procedure first for clean idempotent re-run
IF OBJECT_ID(N'dbo.sp_TinhLuongTheoNhanVien', N'P') IS NOT NULL DROP PROCEDURE dbo.sp_TinhLuongTheoNhanVien;
IF OBJECT_ID(N'dbo.vw_ChiTietPhatLuong', N'V') IS NOT NULL DROP VIEW dbo.vw_ChiTietPhatLuong;
IF OBJECT_ID(N'dbo.vw_ThongKeDanhGia', N'V') IS NOT NULL DROP VIEW dbo.vw_ThongKeDanhGia;
IF OBJECT_ID(N'dbo.vw_BangLuongNhanVien', N'V') IS NOT NULL DROP VIEW dbo.vw_BangLuongNhanVien;
GO

-- 1. Bang nhan su & tai khoan (Users)
IF OBJECT_ID(N'dbo.Users', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.Users (
        user_id         NVARCHAR(16)   NOT NULL CONSTRAINT PK_Users PRIMARY KEY,
        username        NVARCHAR(64)   NOT NULL CONSTRAINT UQ_Users_Username UNIQUE,
        password        NVARCHAR(128)  NOT NULL,
        full_name       NVARCHAR(128)  NOT NULL,
        role            NVARCHAR(16)   NOT NULL,
        department      NVARCHAR(100)  NOT NULL,
        position        NVARCHAR(100)  NOT NULL,
        employment_type NVARCHAR(16)   NOT NULL,
        base_salary     BIGINT         NOT NULL DEFAULT 0,
        hourly_rate     BIGINT         NOT NULL DEFAULT 0,
        worked_hours    INT            NOT NULL DEFAULT 0,
        positive_points INT            NOT NULL DEFAULT 100,
        specialty       NVARCHAR(256)  NULL
    );
END
GO

-- 2. Bang phan ca truc (ShiftLogs)
IF OBJECT_ID(N'dbo.ShiftLogs', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.ShiftLogs (
        shift_id    INT IDENTITY(1,1) NOT NULL CONSTRAINT PK_ShiftLogs PRIMARY KEY,
        shift_date  DATE              NOT NULL,
        shift_name  NVARCHAR(32)      NOT NULL,
        table_id    NVARCHAR(16)      NOT NULL,
        waiter_id   NVARCHAR(16)      NULL CONSTRAINT FK_ShiftLogs_Waiter  FOREIGN KEY REFERENCES dbo.Users(user_id),
        chef_ids    NVARCHAR(64)      NULL,
        ops_ids     NVARCHAR(64)      NULL,
        cashier_id  NVARCHAR(16)      NULL CONSTRAINT FK_ShiftLogs_Cashier FOREIGN KEY REFERENCES dbo.Users(user_id),
        booking_id  NVARCHAR(16)      NULL CONSTRAINT FK_ShiftLogs_Booking FOREIGN KEY REFERENCES dbo.Users(user_id)
    );
END
GO

-- 3. Bang danh gia mang xa hoi & beFood (SocialReviews)
IF OBJECT_ID(N'dbo.SocialReviews', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.SocialReviews (
        review_id         INT            NOT NULL CONSTRAINT PK_SocialReviews PRIMARY KEY,
        platform          NVARCHAR(32)   NOT NULL,
        post_type         NVARCHAR(64)   NOT NULL,
        star_rating       DECIMAL(3,1)   NOT NULL,
        content           NVARCHAR(MAX)  NOT NULL,
        hashtags          NVARCHAR(256)  NULL,
        created_at        DATETIME2(0)   NULL,
        review_date       DATE           NULL,
        table_id          NVARCHAR(16)   NULL,
        dish_name         NVARCHAR(128)  NULL,
        assigned_user_ids NVARCHAR(128)  NULL,
        is_urgent         BIT            NOT NULL DEFAULT 0,
        staff_status      NVARCHAR(24)   NOT NULL DEFAULT N'UNREAD',
        staff_note        NVARCHAR(512)  NULL
    );
    CREATE INDEX IX_SocialReviews_Date ON dbo.SocialReviews(review_date DESC);
    CREATE INDEX IX_SocialReviews_Rating ON dbo.SocialReviews(star_rating);
END
GO

-- 4. Bang nhat ky thuong / phat tru luong (PenaltyLogs)
IF OBJECT_ID(N'dbo.PenaltyLogs', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.PenaltyLogs (
        log_id           INT            NOT NULL CONSTRAINT PK_PenaltyLogs PRIMARY KEY,
        review_id        INT            NOT NULL CONSTRAINT FK_PenaltyLogs_Review FOREIGN KEY REFERENCES dbo.SocialReviews(review_id),
        user_id          NVARCHAR(16)   NOT NULL CONSTRAINT FK_PenaltyLogs_User   FOREIGN KEY REFERENCES dbo.Users(user_id),
        penalty_date     DATE           NULL,
        rating           DECIMAL(3,1)   NOT NULL,
        severity_level   NVARCHAR(64)   NOT NULL,
        points_delta     INT            NOT NULL DEFAULT 0,
        salary_deduction BIGINT         NOT NULL DEFAULT 0,
        reason           NVARCHAR(512)  NULL,
        status           NVARCHAR(16)   NOT NULL DEFAULT N'APPLIED'
    );
    CREATE INDEX IX_PenaltyLogs_User ON dbo.PenaltyLogs(user_id, status);
END
GO

-- 5. Bang thuc don nha hang (Menu)
IF OBJECT_ID(N'dbo.Menu', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.Menu (
        item_id       NVARCHAR(16)   NOT NULL CONSTRAINT PK_Menu PRIMARY KEY,
        category      NVARCHAR(100)  NOT NULL,
        name          NVARCHAR(160)  NOT NULL,
        unit          NVARCHAR(64)   NULL,
        price_vnd     BIGINT         NOT NULL DEFAULT 0,
        price_display NVARCHAR(128)  NULL,
        is_available  BIT            NOT NULL DEFAULT 1
    );
END
GO

-- 6. Bang kenh Fanpage / Bot (Fanpages)
IF OBJECT_ID(N'dbo.Fanpages', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.Fanpages (
        fanpage_id       INT            NOT NULL CONSTRAINT PK_Fanpages PRIMARY KEY,
        platform         NVARCHAR(32)   NOT NULL,
        page_name        NVARCHAR(128)  NOT NULL,
        page_handle      NVARCHAR(128)  NULL,
        category_desc    NVARCHAR(256)  NULL,
        welcome_msg      NVARCHAR(MAX)  NULL,
        external_page_id NVARCHAR(128)  NULL,
        verify_token     NVARCHAR(128)  NULL,
        access_token     NVARCHAR(1024) NULL,
        is_active        BIT            NOT NULL DEFAULT 1
    );
END
GO

-- 7. Bang tin nhan khach hang & phan hoi (Messages)
IF OBJECT_ID(N'dbo.Messages', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.Messages (
        message_id     INT            NOT NULL CONSTRAINT PK_Messages PRIMARY KEY,
        fanpage_id     INT            NOT NULL CONSTRAINT FK_Messages_Fanpage FOREIGN KEY REFERENCES dbo.Fanpages(fanpage_id),
        platform       NVARCHAR(32)   NOT NULL,
        sender_id      NVARCHAR(128)  NOT NULL,
        sender_name    NVARCHAR(128)  NULL,
        direction      NVARCHAR(16)   NOT NULL,
        message_text   NVARCHAR(MAX)  NULL,
        created_at     DATETIME2(0)   NULL,
        is_external_fb BIT            NOT NULL DEFAULT 0
    );
    CREATE INDEX IX_Messages_Fanpage_Time ON dbo.Messages(fanpage_id, created_at DESC);
END
GO

-- 8. Bang phien dang nhap (Sessions)
IF OBJECT_ID(N'dbo.Sessions', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.Sessions (
        token      NVARCHAR(128)  NOT NULL CONSTRAINT PK_Sessions PRIMARY KEY,
        user_id    NVARCHAR(16)   NOT NULL CONSTRAINT FK_Sessions_User FOREIGN KEY REFERENCES dbo.Users(user_id),
        username   NVARCHAR(64)   NOT NULL,
        full_name  NVARCHAR(128)  NOT NULL,
        role       NVARCHAR(16)   NOT NULL,
        department NVARCHAR(100)  NULL,
        expires_at BIGINT         NOT NULL
    );
END
GO

-- ============================================================================
-- VIEW 1: Bang luong & diem tich cuc nhan vien (khop 100% logic hr_engine.c)
-- ============================================================================
CREATE VIEW dbo.vw_BangLuongNhanVien AS
WITH StaffPayroll AS (
    SELECT
        u.user_id,
        u.username,
        u.full_name,
        u.department,
        u.position,
        u.employment_type,
        CASE
            WHEN u.employment_type = N'PART_TIME' THEN u.hourly_rate * CAST(u.worked_hours AS BIGINT)
            ELSE u.base_salary
        END AS gross_salary,
        ISNULL(SUM(CASE WHEN p.status = N'APPLIED' AND p.salary_deduction > 0 THEN p.salary_deduction ELSE 0 END), 0) AS total_deduction_raw,
        ISNULL(SUM(CASE WHEN p.status = N'APPLIED' AND p.points_delta < 0 THEN 1 ELSE 0 END), 0) AS violation_count,
        u.positive_points
    FROM dbo.Users u
    LEFT JOIN dbo.PenaltyLogs p ON p.user_id = u.user_id
    WHERE u.role = N'STAFF'
    GROUP BY
        u.user_id, u.username, u.full_name, u.department, u.position,
        u.employment_type, u.base_salary, u.hourly_rate, u.worked_hours, u.positive_points
)
SELECT
    user_id,
    username,
    full_name,
    department,
    position,
    employment_type,
    gross_salary,
    total_deduction_raw,
    (gross_salary * 30) / 100 AS max_deduction_30pct,
    CASE
        WHEN total_deduction_raw > (gross_salary * 30) / 100 THEN (gross_salary * 30) / 100
        ELSE total_deduction_raw
    END AS total_deduction_effective,
    gross_salary - CASE
        WHEN total_deduction_raw > (gross_salary * 30) / 100 THEN (gross_salary * 30) / 100
        ELSE total_deduction_raw
    END AS net_salary,
    CAST(CASE WHEN total_deduction_raw > (gross_salary * 30) / 100 THEN 1 ELSE 0 END AS BIT) AS is_capped_30pct,
    positive_points,
    violation_count,
    CASE
        WHEN positive_points >= 90 THEN N'An toàn'
        WHEN positive_points >= 75 THEN N'Nhắc nhở'
        WHEN positive_points >= 50 THEN N'Cảnh cáo'
        ELSE N'Báo động đỏ — Cần xử lý kỷ luật'
    END AS status_badge
FROM StaffPayroll;
GO

-- ============================================================================
-- VIEW 2: Thong ke danh gia theo kenh & loai bai
-- ============================================================================
CREATE VIEW dbo.vw_ThongKeDanhGia AS
SELECT
    platform,
    post_type,
    COUNT(*) AS total_reviews,
    CAST(AVG(CAST(star_rating AS FLOAT)) AS DECIMAL(4,2)) AS avg_star_rating,
    SUM(CASE WHEN star_rating >= 4.0 THEN 1 ELSE 0 END) AS positive_reviews,
    SUM(CASE WHEN star_rating <= 2.5 THEN 1 ELSE 0 END) AS negative_reviews,
    SUM(CASE WHEN is_urgent = 1 THEN 1 ELSE 0 END) AS urgent_reviews
FROM dbo.SocialReviews
GROUP BY platform, post_type;
GO

-- ============================================================================
-- VIEW 3: Chi tiet lich su phat / thuong gan voi nhan vien & danh gia
-- ============================================================================
CREATE VIEW dbo.vw_ChiTietPhatLuong AS
SELECT
    p.log_id,
    p.penalty_date,
    p.user_id,
    u.full_name,
    u.department,
    p.review_id,
    r.post_type,
    p.rating,
    p.severity_level,
    p.points_delta,
    p.salary_deduction,
    p.status,
    p.reason
FROM dbo.PenaltyLogs p
JOIN dbo.Users u ON u.user_id = p.user_id
JOIN dbo.SocialReviews r ON r.review_id = p.review_id;
GO

-- ============================================================================
-- STORED PROCEDURE: Tra cuu bang luong & lich su phat theo ma nhan vien
-- ============================================================================
CREATE PROCEDURE dbo.sp_TinhLuongTheoNhanVien
    @UserId NVARCHAR(16) = NULL
AS
BEGIN
    SET NOCOUNT ON;
    SELECT *
    FROM dbo.vw_BangLuongNhanVien
    WHERE (@UserId IS NULL OR user_id = @UserId)
    ORDER BY positive_points ASC, user_id ASC;

    IF @UserId IS NOT NULL
    BEGIN
        SELECT *
        FROM dbo.vw_ChiTietPhatLuong
        WHERE user_id = @UserId
        ORDER BY log_id DESC;
    END
END
GO


-- ============================================================================
-- DATA IMPORT (Generated from data/*.csv on 2026-12-24 21:36:33)
-- ============================================================================
USE [BigFoodDB];
GO
DELETE FROM dbo.Sessions;
DELETE FROM dbo.Messages;
DELETE FROM dbo.PenaltyLogs;
DELETE FROM dbo.ShiftLogs;
DELETE FROM dbo.SocialReviews;
DELETE FROM dbo.Fanpages;
DELETE FROM dbo.Menu;
DELETE FROM dbo.Users;
DBCC CHECKIDENT ('dbo.ShiftLogs', RESEED, 0);
GO
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U01',N'admin',N'<REDACTED_PASSWORD>',N'Nguyễn Hoàng Long',N'MANAGER',N'Ban Quản Lý',N'Quản lý nhà hàng',N'FULL_TIME',25000000,0,160,100,N'Điều hành tổng');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U02',N'bep1',N'<REDACTED_PASSWORD>',N'Trần Minh Đức',N'STAFF',N'Bếp & An toàn thực phẩm',N'Bếp trưởng ca',N'FULL_TIME',20000000,0,160,0,N'Lẩu gà đen;Gà đen;Gà ta;Súp;Nộm;Rau xào;Khai vị');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U03',N'phucvu_ft',N'<REDACTED_PASSWORD>',N'Lê Thu Hà',N'STAFF',N'Phục vụ & CSKH',N'Nhân viên Phục vụ',N'FULL_TIME',8500000,0,160,90,N'B01;B03;B05');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U04',N'phucvu_pt',N'<REDACTED_PASSWORD>',N'Phạm Gia Bảo',N'STAFF',N'Phục vụ & CSKH',N'Phục vụ Part-time',N'PART_TIME',0,30000,100,80,N'B02;B04');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U05',N'thungan1',N'<REDACTED_PASSWORD>',N'Nguyễn Thị Mai',N'STAFF',N'Tài chính & Giá cả',N'Thu ngân ca',N'FULL_TIME',11000000,0,160,100,N'POS;Hóa đơn;Thanh toán');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U06',N'ketoan1',N'<REDACTED_PASSWORD>',N'Đỗ Quỳnh Anh',N'STAFF',N'Tài chính & Giá cả',N'Kế toán Tài chính',N'FULL_TIME',17000000,0,160,100,N'Bảng giá;VAT;Đối soát');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U07',N'vanhanh1',N'<REDACTED_PASSWORD>',N'Hoàng Văn Nam',N'STAFF',N'Không gian & Vận hành',N'NV Vệ sinh & Vận hành',N'FULL_TIME',10000000,0,160,70,N'Nhà vệ sinh;Vệ sinh;Điều hòa;Bàn ghế');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U08',N'booking1',N'<REDACTED_PASSWORD>',N'Vũ Thảo Linh',N'STAFF',N'Đặt bàn, Giao hàng & Truyền thông',N'Trực Page & Điều phối đơn',N'FULL_TIME',12000000,0,160,100,N'Đặt bàn;Giao hàng;Facebook;Telegram');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U09',N'vodangthinh',N'<REDACTED_PASSWORD>',N'Võ Đăng Thịnh',N'MANAGER',N'Ban Quản Lý',N'Chủ nhà hàng',N'FULL_TIME',30000000,0,160,100,N'Quản trị cấp cao');
INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (N'U10',N'vophuthinh',N'<REDACTED_PASSWORD>',N'Võ Phú Thịnh',N'STAFF',N'Phục vụ & CSKH',N'Nhân viên CSKH',N'FULL_TIME',8000000,0,160,100,N'CSKH;Hỗ trợ bàn');
INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (N'2026-12-01',N'CA_CHINH',N'B01',N'U03',N'U02',N'U07',N'U05',N'U08');
INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (N'2026-12-01',N'CA_CHINH',N'B02',N'U04',N'U02',N'U07',N'U05',N'U08');
INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (N'2026-12-01',N'CA_CHINH',N'B03',N'U03',N'U02',N'U07',N'U05',N'U08');
INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (N'2026-12-01',N'CA_CHINH',N'B04',N'U04',N'U02',N'U07',N'U05',N'U08');
INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (N'2026-12-01',N'CA_CHINH',N'B05',N'U03',N'U02',N'U07',N'U05',N'U08');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (70,N'Facebook',N'Đánh giá sao',1,N'Món Lẩu bị nguội và quá mặn',N'#BigFood',N'2026-12-01 21:37:11',N'2026-12-01',N'B01',N'Lẩu Hải Sản',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (66,N'Facebook',N'Đánh giá sao',1,N'T thấy quán này làm ăn lề mề chậm chạp quá',N'#BigFood #FacebookRating',N'2026-11-30 15:48:26',N'2026-11-30',N'',N'',N'',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (65,N'Facebook',N'Đánh giá sao',1,N'[Phú Thịnh] 1 sao - quán bắt chờ quá lâu',N'#BigFood #FacebookReview',N'2026-11-30 15:43:43',N'2026-11-30',N'',N'',N'',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (93,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #19] dở quá. mua phần 2 con mà có chút xíu, nãy quên coi comment, đừng mua nha quý vị',N'#beFood #BigFood',N'2026-12-24 19:13:15',N'2026-07-20',N'',N'Ếch kho Singapore 2 con',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (87,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #13] đặt 2 con giao 1 con, Sai/Thiếu món',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-09-20',N'',N'Ếch kho Singapore 2 con',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (77,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #03] giao thiếu cơm, Sai/Thiếu món',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-09-21',N'',N'Cháo Ếch Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (67,N'Facebook',N'Đánh giá sao',1,N'[Phú Thịnh] 1 sao- pizza quá dở',N'#BigFood #FacebookReview',N'2026-11-30 23:22:57',N'2026-11-30',N'',N'',N'',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (72,N'Telegram',N'Đánh giá sao',1,N'Phục vụ thái độ kém, lơ khách và quên món',N'#BigFood',N'2026-12-01 21:37:15',N'2026-12-01',N'B02',N'',N'U04',1,N'APPEALED',N'Lúc đó quán quá tải giờ cao điểm, em đã xin lỗi và tặng tráng miệng cho bàn B02');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (69,N'Facebook',N'Đánh giá sao',1.5,N'[Phú Thịnh] à không t đánh giá nhầm, t muốn đánh 1,5 sao thôi - pizza vẫn dở',N'#BigFood #FacebookReview',N'2026-11-30 23:23:53',N'2026-11-30',N'',N'',N'',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (84,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #10] không biết có hư không mà ăn chua lè. kh ăn đc',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-04-01',N'',N'Cháo Ếch Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (79,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #05] CHÁO CÓ MÙI THUỐC BẮC LÀ SAO, Không hợp khẩu vị, Không đảm bảo vệ sinh',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-07-16',N'',N'Cháo Ếch Singapore',N'U07',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (74,N'Facebook',N'Đánh giá sao',3,N'Món Lẩu bị nguội nhạt và nhân viên phục vụ thái độ kém lên món chậm',N'#BigFood',N'2026-12-01 21:37:15',N'2026-12-01',N'B01',N'Lẩu Hải Sản',N'U02;U03',1,N'RESOLVED',N'Bếp đã đổi nồi lẩu nóng mới ngay và nguyên nhân do bếp từ bàn B01 chập điện');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (71,N'Facebook',N'Đánh giá sao',2,N'Phục vụ thái độ lơ khách, lên nước chậm',N'#BigFood',N'2026-12-01 21:37:11',N'2026-12-01',N'B01',N'Nước ép',N'U03',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (86,N'Facebook',N'Đánh giá beFood',2,N'[Khách beFood #12] thiếu nước, Sai/Thiếu món',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-08-04',N'',N'Cháo Ếch Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (73,N'Facebook',N'Đánh giá sao',2,N'Nhà vệ sinh bẩn, có mùi',N'#BigFood',N'2026-12-01 21:37:15',N'2026-12-01',N'B03',N'',N'U07',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (92,N'Facebook',N'Đánh giá beFood',2,N'[Khách beFood #18] đặt hai con mà có chút xíu à',N'#beFood #BigFood',N'2026-12-24 19:13:15',N'2026-12-15',N'',N'Ếch kho Singapore 2 con',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (83,N'Facebook',N'Đánh giá beFood',2,N'[Khách beFood #09] mặn quá..',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-09-09',N'',N'Cháo Ếch Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (76,N'Facebook',N'Đánh giá beFood',3,N'[Khách beFood #02] Mình đặt hương tỏi mà giao lá dứa là sao nữa, đậu bắp với bắp cải như nhìn đồ dạt vậy đó, cắt phần hư ra rồi đem đi luộc, Sai/Thiếu món',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-10-06',N'',N'Cháo Ếch Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (88,N'Facebook',N'Đánh giá beFood',3,N'[Khách beFood #14] ech quá ngọt, Không hợp khẩu vị',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-11-23',N'',N'Ếch kho Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (82,N'Facebook',N'Đánh giá beFood',3,N'[Khách beFood #08] ếch kho bị ngọt quá',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-07-17',N'',N'Ếch kho Singapore',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (57,N'Facebook',N'Đánh giá sao',4,N'[Võ Đăng Thịnh] 4 sao đồ ăn nóng rất ngon không gian sạch sẽ',N'#BigFood #FacebookReview',N'2026-11-30 12:58:03',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (59,N'Facebook',N'Đánh giá sao',4.5,N'[Nguyễn Quang Minh] 4.5 sao nhân viên nhiệt tình món ăn chuẩn vị',N'#BigFood #FacebookReview',N'2026-11-30 13:22:30',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (91,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #17] ngon nhen',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-07-07',N'',N'Cháo hương hành - Ếch kho Singapore sả 2 con',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (90,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #16] good',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-09-18',N'',N'Cháo Ếch Singapore',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (89,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #15] quên ổ bánh mì của em zậy sốp',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-09-21',N'',N'Bánh mì cóc đặc ruột',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (85,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #11] món ngon. giá tốt., Đóng gói tốt, Ngon xỉu, Đáng đồng tiền, Sạch sẽ',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-10-08',N'',N'Cháo hương tỏi - Ếch kho Singapore 1 con',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (81,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #07] quán ruột, đồ ăn ngon, sạch sẽ, hợp khẩu vị',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-08-09',N'',N'Cháo Ếch Singapore',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (80,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #06] thiếu cháo thêm',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-04-16',N'',N'Cháo Ếch Singapore',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (78,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #04] cháo ngon, Sạch sẽ, Đáng đồng tiền, Ngon xỉu, Đóng gói tốt',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-04-13',N'',N'Cháo Ếch Singapore',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (75,N'Facebook',N'Đánh giá beFood',5,N'[Khách beFood #01] Ngon xỉu, Đáng đồng tiền, Đóng gói tốt, Sạch sẽ',N'#beFood #BigFood',N'2026-12-24 19:13:14',N'2026-11-29',N'',N'Cháo hương lá dứa - Ếch kho Singapore 2 con',N'U02',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (68,N'Facebook',N'Đánh giá sao',5,N'[Phú Thịnh] t muốn thay đổi đánh giá thành 5 sao - pizza rất ngon',N'#BigFood #FacebookReview',N'2026-11-30 23:23:16',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (64,N'Telegram',N'Đánh giá sao',5,N'[:3 (@meomaybe04)] món ăn ngon phục vụ tốt',N'#BigFood #TelegramReview',N'2026-11-30 15:19:27',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (63,N'Telegram',N'Đánh giá sao',5,N'[Huy Dang] Đồ ăn ngon và nhân viên phục vụ nhanh',N'#BigFood #TelegramReview',N'2026-11-30 14:57:54',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (62,N'Facebook',N'Đánh giá sao',5,N'[Quang Huy] 5 sao salad trộn',N'#BigFood #FacebookReview',N'2026-11-30 13:27:29',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (61,N'Facebook',N'Đánh giá sao',5,N'[Quang Huy] 5 sao không gian',N'#BigFood #FacebookReview',N'2026-11-30 13:27:13',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (60,N'Facebook',N'Đánh giá sao',5,N'[Quang Huy] 5 sao phục vụ',N'#BigFood #FacebookReview',N'2026-11-30 13:26:49',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (58,N'Facebook',N'Đánh giá sao',5,N'Đồ ăn ngon hợp vệ sinh tuyệt vời!!!',N'#BigFood #FacebookRating',N'2026-11-30 13:04:13',N'2026-11-30',N'',N'',N'',0,N'UNREAD',N'');
INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (94,N'Facebook',N'Đánh giá beFood',1,N'[Khách beFood #20] đặt cháo tỏi giao cháo trắng với vỏn vẹn câu trên nắp hộp là hết tỏi :))) ko dám gọi báo khách 1 câu nữa',N'#beFood #BigFood',N'2026-12-24 19:13:15',N'2026-03-09',N'',N'Cháo hương tỏi',N'U02',1,N'UNREAD',N'');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (1,70,N'U02',N'2026-12-01',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'Bàn B01 | Món Lẩu bị nguội và quá mặn',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (2,71,N'U03',N'2026-12-01',2,N'Mức 2 - Trung bình',-10,170000,N'Bàn B01 | Phục vụ thái độ lơ khách, lên nước chậm',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (3,72,N'U04',N'2026-12-01',1,N'Mức 3 - Nghiêm trọng',-20,120000,N'Bàn B02 | Phục vụ thái độ kém, lơ khách và quên món',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (4,73,N'U07',N'2026-12-01',2,N'Mức 2 - Trung bình',-10,200000,N'Bàn B03 | Nhà vệ sinh bẩn, có mùi',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (5,74,N'U02',N'2026-12-01',3,N'Mức 1 - Nhẹ',-5,200000,N'Bàn B01 | Món Lẩu bị nguội nhạt và nhân viên phục vụ thái độ kém lên món chậm',N'WAIVED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (6,74,N'U03',N'2026-12-01',3,N'Mức 1 - Nhẹ',-5,85000,N'Bàn B01 | Món Lẩu bị nguội nhạt và nhân viên phục vụ thái độ kém lên món chậm',N'WAIVED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (7,75,N'U02',N'2026-11-29',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #01] Ngon xỉu, Đáng đồng tiền, Đóng gói tốt, Sạch sẽ',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (8,76,N'U02',N'2026-10-06',3,N'Mức 1 - Nhẹ',-5,200000,N'[Khách beFood #02] Mình đặt hương tỏi mà giao lá dứa là sao nữa, đậu bắp với bắp cải như nhìn đồ dạt vậy đó, cắt phần hư ra rồi đem đi luộc, Sai/Thiếu món',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (9,77,N'U02',N'2026-09-21',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'[Khách beFood #03] giao thiếu cơm, Sai/Thiếu món',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (10,78,N'U02',N'2026-04-13',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #04] cháo ngon, Sạch sẽ, Đáng đồng tiền, Ngon xỉu, Đóng gói tốt',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (11,79,N'U07',N'2026-07-16',1,N'Mức 3 - Nghiêm trọng',-20,500000,N'[Khách beFood #05] CHÁO CÓ MÙI THUỐC BẮC LÀ SAO, Không hợp khẩu vị, Không đảm bảo vệ sinh',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (12,80,N'U02',N'2026-04-16',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #06] thiếu cháo thêm',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (13,81,N'U02',N'2026-08-09',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #07] quán ruột, đồ ăn ngon, sạch sẽ, hợp khẩu vị',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (14,82,N'U02',N'2026-07-17',3,N'Mức 1 - Nhẹ',-5,200000,N'[Khách beFood #08] ếch kho bị ngọt quá',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (15,83,N'U02',N'2026-09-09',2,N'Mức 2 - Trung bình',-10,400000,N'[Khách beFood #09] mặn quá..',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (16,84,N'U02',N'2026-04-01',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'[Khách beFood #10] không biết có hư không mà ăn chua lè. kh ăn đc',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (17,85,N'U02',N'2026-10-08',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #11] món ngon. giá tốt., Đóng gói tốt, Ngon xỉu, Đáng đồng tiền, Sạch sẽ',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (18,86,N'U02',N'2026-08-04',2,N'Mức 2 - Trung bình',-10,400000,N'[Khách beFood #12] thiếu nước, Sai/Thiếu món',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (19,87,N'U02',N'2026-09-20',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'[Khách beFood #13] đặt 2 con giao 1 con, Sai/Thiếu món',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (20,88,N'U02',N'2026-11-23',3,N'Mức 1 - Nhẹ',-5,200000,N'[Khách beFood #14] ech quá ngọt, Không hợp khẩu vị',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (21,89,N'U02',N'2026-09-21',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #15] quên ổ bánh mì của em zậy sốp',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (22,90,N'U02',N'2026-09-18',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #16] good',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (23,91,N'U02',N'2026-07-07',5,N'Khen thưởng 5 sao',2,0,N'[Khách beFood #17] ngon nhen',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (24,92,N'U02',N'2026-12-15',2,N'Mức 2 - Trung bình',-10,400000,N'[Khách beFood #18] đặt hai con mà có chút xíu à',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (25,93,N'U02',N'2026-07-20',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'[Khách beFood #19] dở quá. mua phần 2 con mà có chút xíu, nãy quên coi comment, đừng mua nha quý vị',N'APPLIED');
INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (26,94,N'U02',N'2026-03-09',1,N'Mức 3 - Nghiêm trọng',-20,1000000,N'[Khách beFood #20] đặt cháo tỏi giao cháo trắng với vỏn vẹn câu trên nắp hộp là hết tỏi :))) ko dám gọi báo khách 1 câu nữa',N'APPLIED');
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M01',N'Khai vị',N'Ngô chiên',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M02',N'Khai vị',N'Khoai chiên',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M03',N'Khai vị',N'Bánh mì chiên',N'đĩa',20000,N'20.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M04',N'Khai vị',N'Bánh bao chiên',N'đĩa',30000,N'30.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M05',N'Súp các loại',N'Súp cá hồi',N'bát',20000,N'20.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M06',N'Súp các loại',N'Súp cua',N'bát',25000,N'25.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M07',N'Súp các loại',N'Súp hải sản',N'bát',25000,N'25.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M08',N'Súp các loại',N'Súp gà ngô kem',N'bát',15000,N'15.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M09',N'Súp các loại',N'Súp rau thôn dã',N'bát',20000,N'20.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M10',N'Súp các loại',N'Súp lươn',N'bát',20000,N'20.000đ/bát',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M11',N'Rau theo mùa',N'Rau bò khai xào tỏi',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M12',N'Rau theo mùa',N'Rau dớn xào đu đủ',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M13',N'Rau theo mùa',N'Rau bí xào',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M14',N'Rau theo mùa',N'Rau muống xào',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M15',N'Rau theo mùa',N'Mùng tơi xào',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M16',N'Rau theo mùa',N'Rau lang xào',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M17',N'Rau theo mùa',N'Ngọn su su xào',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M18',N'Rau theo mùa',N'Rau bí xào nấm tươi',N'đĩa',70000,N'70.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M19',N'Nộm và Salad',N'Nộm ngó sen tôm thịt',N'đĩa',180000,N'180.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M20',N'Nộm và Salad',N'Nộm sứa phồng tôm',N'đĩa',60000,N'60.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M21',N'Nộm và Salad',N'Nộm dưa cà',N'đĩa',40000,N'40.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M22',N'Nộm và Salad',N'Nộm rau má',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M23',N'Nộm và Salad',N'Nộm rau dớn',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M24',N'Nộm và Salad',N'Nộm hoa chuối',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M25',N'Nộm và Salad',N'Salat rau trộn cá ngừ',N'đĩa',100000,N'100.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M26',N'Nộm và Salad',N'Salat rau trộn',N'đĩa',60000,N'60.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M27',N'Nộm và Salad',N'Salat rau mầm',N'đĩa',60000,N'60.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M28',N'Nộm và Salad',N'Salat củ quả',N'đĩa',100000,N'100.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M29',N'Nộm và Salad',N'Salat dầu dấm',N'đĩa',50000,N'50.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M30',N'Gà ta',N'Gà tần thuốc bắc ngải cứu',N'con',350000,N'350.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M31',N'Gà ta',N'Gà hấp lá chanh',N'mâm 6 / mâm 8',200000,N'200.000đ/mâm 6 - 230.000đ/mâm 8',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M32',N'Gà ta',N'Gà ủ muối hột',N'con',400000,N'400.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M33',N'Gà ta',N'Gà nướng ngũ vị',N'con',400000,N'400.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M34',N'Gà ta',N'Gà xào nấm tươi',N'đĩa',200000,N'200.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M35',N'Gà ta',N'Gà hấp cải xanh nấm hương',N'đĩa',250000,N'250.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M36',N'Gà ta',N'Gà hấp mắm nhĩ',N'đĩa',250000,N'250.000đ/đĩa',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M37',N'Gà ta',N'Gỏi gà xé chua ngọt',N'1/2 con',200000,N'200.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M38',N'Gà ta',N'Gà sốt dầu hào',N'1/2 con',230000,N'230.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M39',N'Gà ta',N'Gà rang muối',N'1/2 con',230000,N'230.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M40',N'Gà ta',N'Gà rang gừng',N'1/2 con',200000,N'200.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M41',N'Gà ta',N'Gà xào gừng',N'1/2 con',200000,N'200.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M42',N'Gà ta',N'Canh gà gừng',N'1/2 con',200000,N'200.000đ/1/2 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M43',N'Gà ta',N'Gà chiên mắm',N'1 con',350000,N'350.000đ/1 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M44',N'Gà ta',N'Gà quay mật ong',N'1 con',400000,N'400.000đ/1 con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M45',N'Gà đen',N'Gà đen nướng mọi',N'con',500000,N'500.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M46',N'Gà đen',N'Gà đen hấp lá chanh',N'con',500000,N'500.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M47',N'Gà đen',N'Gà đen ủ muối hột',N'con',500000,N'500.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M48',N'Gà đen',N'Gà đen xào gừng',N'con',500000,N'500.000đ/con',1);
INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (N'M49',N'Gà đen',N'Lẩu gà đen dân tộc',N'nồi 1 con',700000,N'700.000đ/nồi 1 con',1);
INSERT INTO dbo.Fanpages (fanpage_id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active) VALUES (1,N'Facebook',N'BigFood',N'@bigfood.restaurant.vn',N'Nhà hàng American Pizza & Bánh Mỳ Hảo Hạng',N'Chào bạn đến với Fanpage BigFood Restaurant! Nhắn tin trực tiếp để đặt bàn, gọi món hoặc phản ánh chất lượng dịch vụ nhé!',N'1513310851857341',N'bigfood_verify_2026',N'<REDACTED_TOKEN>',1);
INSERT INTO dbo.Fanpages (fanpage_id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active) VALUES (2,N'Instagram',N'BigFood Instagram Official',N'@bigfood.instagram',N'Nhắn tin DM Instagram & Ưu đãi Check-in',N'Hello bạn từ Instagram! Nhắn tin DM cho BigFood để đặt bàn, hỏi menu hoặc nhận ưu đãi check-in nhé!',N'',N'bigfood_ig_verify_2026',N'',1);
INSERT INTO dbo.Fanpages (fanpage_id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active) VALUES (3,N'Telegram',N'BigFood Telegram Bot',N'@BigFood_NhaHang_bot',N'Dat ban & CSKH tuc thi qua Telegram',N'Xin chao! Nhan tin toi Bot Telegram cua BigFood de dat ban, goi mon hoac phan anh dich vu nhe!',N'BigFood_NhaHang_bot',N'bigfood_tg_2026',N'<REDACTED_TOKEN>',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (1,1,N'Facebook',N'fb_a******uan',N'Nguyễn Minh Tuấn (Acc FB #2)',N'INBOUND',N'Chào Fanpage BigFood, tối nay 19h30 mình cần đặt bàn cho 6 người khu yên tĩnh được không ạ?',N'2026-11-27 13:50:00',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (2,1,N'Facebook',N'fb_a******uan',N'Nguyễn Minh Tuấn (Acc FB #2)',N'OUTBOUND',N'Chào bạn Minh Tuấn! Bộ phận Đặt bàn BigFood đã giữ bàn VIP 6 người lúc 19h30 tối nay cho bạn rồi ạ.',N'2026-11-27 13:52:00',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (3,2,N'Instagram',N'ig_a******anh',N'Trần Lan Anh (Instagram)',N'INBOUND',N'Shop ơi đơn giao Pizza bò xào mã #BF209 vừa nhận bị nguội và thiếu 1 phần nước ngọt!',N'2026-11-27 14:02:00',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (4,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'INBOUND',N'Cho minh xin menu va dia chi nha hang',N'2026-11-29 16:34:40',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (5,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'INBOUND',N'Cho minh xin menu va dia chi nha hang',N'2026-11-29 16:35:00',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (6,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'OUTBOUND',N'Da BigFood gui menu cho ban qua Instagram DM a!',N'2026-11-29 16:35:00',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (7,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'OUTBOUND',N'Da BigFood gui menu cho ban qua Instagram DM a!',N'2026-11-29 16:35:19',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (8,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'INBOUND',N'Cho minh xin menu va dia chi nha hang',N'2026-11-29 16:35:34',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (9,2,N'Instagram',N'ig_t******h_1',N'Khach Instagram Test',N'OUTBOUND',N'Da BigFood gui menu cho ban qua Instagram DM a!',N'2026-11-29 16:35:34',0);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (10,2,N'Instagram',N'ig_w******_99',N'Instagram User (ig_webhook_user_99)',N'INBOUND',N'Nha hang con ban toi nay khong?',N'2026-11-29 16:35:35',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (11,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn hỏi menu',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (12,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ chào Võ Đăng Thịnh, BigFood phục vụ từ 08:00 - 22:00 mỗi ngày ạ! Món bán chạy nhất hiện tại: Pizza Bò Xào Phô Mai (189k), Bánh Mỳ Bò Nướng (65k) và Combo Gia Đình (349k). Bạn muốn đặt bàn hay đặt giao món nào ạ?',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (13,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Cho mình hỏi địa chỉ',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (14,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Hello',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (15,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (16,1,N'Facebook',N'2922******602',N'Anh Quynh',N'OUTBOUND',N'[BigFood Restaurant] Chào Anh Quynh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (17,1,N'Facebook',N'2922******602',N'Anh Quynh',N'INBOUND',N'Menu',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (18,1,N'Facebook',N'2922******602',N'Anh Quynh',N'OUTBOUND',N'[BigFood Restaurant] Chào Anh Quynh! MENU BIGFOOD: • Pizza Bò Xào Phô Mai: 189k | Pizza Hải Sản: 209k • Bánh Mỳ Bò Nướng: 65k | Burger Bò Mỹ: 95k • Salad Trộn: 55k | Khoai Tây Chiên: 45k | Nước uống: 29k • Combo Gia Đình (4 người): 349k',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (19,1,N'Facebook',N'2922******602',N'Anh Quynh',N'INBOUND',N'Địa chỉ',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (20,1,N'Facebook',N'2922******602',N'Anh Quynh',N'OUTBOUND',N'[BigFood Restaurant] Chào Anh Quynh! ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (21,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Chào Quang Huy! GIỜ MỞ CỬA: 08:00 - 22:00 tất cả các ngày (kể cả T7, CN & Lễ).',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (22,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'mình muốn đặt bàn',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (23,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Chào Quang Huy! ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (24,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'bạn bè',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (25,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Quang Huy vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (26,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Tên Anh Minh',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (27,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Sdt 0397499326',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (28,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] Chào Nguyễn Quang Minh! HOTLINE: (04) 9500 9600 (hỗ trợ 08:00 - 22:00 hằng ngày).',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (29,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Pass wiffi',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (30,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (31,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'INBOUND',N'alo',N'2026-11-29 17:22:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (32,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-29 17:22:36',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (33,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'cac',N'2026-11-29 17:27:18',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (34,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'e',N'2026-11-29 17:27:18',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (35,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 17:27:19',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (36,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'??',N'2026-11-29 17:27:26',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (37,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'thg cho',N'2026-11-29 17:27:36',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (38,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 17:27:36',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (39,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'toi muon dat ban',N'2026-11-29 17:27:56',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (40,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] Chào Nguyễn Thanh Long! 📅 ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? 📝 Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-29 17:27:56',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (41,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] Chào Nguyễn Thanh Long! ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-29 17:28:12',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (42,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'12h toi den',N'2026-11-29 17:28:12',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (43,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 17:28:12',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (44,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'>>>',N'2026-11-29 17:28:24',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (45,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'sdt 0123456789',N'2026-11-29 17:28:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (46,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'INBOUND',N'alo shop',N'2026-11-29 18:24:11',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (47,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'OUTBOUND',N'[BigFood Restaurant] Chào Lê Hoàng Phúc Lộc ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-29 18:24:12',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (48,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'OUTBOUND',N'[BigFood Restaurant] Chào Lê Hoàng Phúc Lộc ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-29 18:24:25',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (49,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'OUTBOUND',N'vip',N'2026-11-29 18:24:31',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (50,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'c',N'2026-11-29 20:45:56',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (51,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 20:45:57',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (52,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'hi',N'2026-11-29 20:46:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (53,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'có bàn k shop',N'2026-11-29 20:46:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (54,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'hí ae',N'2026-11-29 20:46:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (55,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 20:46:14',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (56,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'g mới rep',N'2026-11-29 20:46:14',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (57,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 20:46:15',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (58,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 20:46:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (59,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Cho t đặt bàn',N'2026-11-29 20:46:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (60,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! 📅 ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? 📝 Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-29 20:46:31',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (61,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'shop như sit',N'2026-11-29 20:46:31',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (62,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-29 20:46:46',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (63,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Sinh nhật của Long 12 , 25-03 , 100 người , Long + 090999999',N'2026-11-29 20:47:20',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (64,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! 📅 ĐẶT bàn cho 100 khách: BigFood đã ghi nhận dịp đặc biệt của bạn! 📝 Hướng dẫn đặt nhanh: Bạn nhắn thêm Ngày giờ đến + Số người + Tên & SĐT để nhân viên giữ bàn đẹp nhất cho mình nhé!',N'2026-11-29 20:47:20',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (65,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! ĐẶT bàn cho 100 khách: BigFood đã ghi nhận dịp đặc biệt của bạn! Hướng dẫn đặt nhanh: Bạn nhắn thêm Ngày giờ đến + Số người + Tên & SĐT để nhân viên giữ bàn đẹp nhất cho mình nhé!',N'2026-11-29 20:47:36',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (66,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Ngày 25-3 , 4 g sáng , Long sdt : 0908999999',N'2026-11-29 20:49:53',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (67,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! 📞 HOTLINE: (04) 9500 9600 (hỗ trợ 08:00 - 22:00 hằng ngày).',N'2026-11-29 20:49:53',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (68,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! HOTLINE: (04) 9500 9600 (hỗ trợ 08:00 - 22:00 hằng ngày).',N'2026-11-29 20:50:09',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (69,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'gay',N'2026-11-29 20:52:24',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (70,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Địa chỉ',N'2026-11-29 20:58:21',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (71,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! 📍 ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-29 20:58:21',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (72,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-29 20:58:37',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (73,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'ban co dat ban khong a de shop len don',N'2026-11-29 21:01:35',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (74,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Đơn má m',N'2026-11-29 22:08:38',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (75,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Shop nói khách gay',N'2026-11-29 22:08:38',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (76,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 22:08:39',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (77,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'anh còn cần đặt bàn không ạ',N'2026-11-29 22:47:57',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (78,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Đ',N'2026-11-29 22:48:14',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (79,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-29 22:48:15',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (80,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (81,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh! ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (82,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (83,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (84,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'OUTBOUND',N'[BigFood Restaurant] Chào Lê Hoàng Phúc Lộc ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (85,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ chào Võ Đăng Thịnh, BigFood phục vụ từ 08:00 - 22:00 mỗi ngày ạ! Món bán chạy nhất hiện tại: Pizza Bò Xào Phô Mai (189k), Bánh Mỳ Bò Nướng (65k) và Combo Gia Đình (349k). Bạn muốn đặt bàn hay đặt giao món nào ạ?',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (86,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:12:06',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (87,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn đánh giá',N'2026-11-30 12:33:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (88,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:33:14',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (89,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'🤖 [BigFood AI] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (90,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'🤖 [BigFood AI] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (91,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'🤖 [BigFood AI] Chào Phú Thịnh! 📍 ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (92,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'🤖 [BigFood AI] BigFood thành thật xin lỗi Phú Thịnh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (93,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'🤖 [BigFood AI] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (94,1,N'Facebook',N'3004******816',N'Lê Hoàng Phúc Lộc',N'OUTBOUND',N'🤖 [BigFood AI] Chào Lê Hoàng Phúc Lộc ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:42:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (95,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn đánh giá',N'2026-11-30 12:53:31',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (96,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Võ Đăng Thịnh rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 12:53:31',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (97,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Hello',N'2026-11-30 12:57:10',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (98,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 12:57:11',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (99,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn đánh giá',N'2026-11-30 12:57:26',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (100,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Võ Đăng Thịnh rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 12:57:27',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (101,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'4 sao đồ ăn nóng rất ngon không gian sạch sẽ',N'2026-11-30 12:58:03',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (102,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Võ Đăng Thịnh rất nhiều đã dành tặng 4 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Không gian & Vận hành). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 12:58:03',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (103,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Tôi mún đánh giá',N'2026-11-30 13:21:17',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (104,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Nguyễn Quang Minh rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 13:21:18',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (105,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'4.5 sao nhân viên nhiệt tình món ăn chuẩn vị',N'2026-11-30 13:22:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (106,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Nguyễn Quang Minh rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Bếp & An toàn thực phẩm). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 13:22:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (107,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'🤖 [BigFood AI] Chào Quang Huy! 📅 ĐẶT bàn: Quán vẫn còn bàn trống ạ! • Cho mình hỏi bạn đặt bàn để làm gì ạ (ăn gia đình/bạn bè, hẹn hò, sinh nhật hay tiếp khách) để shop chọn vị trí bàn phù hợp nhất? 📝 Hướng dẫn đặt nhanh: Nhắn giúp shop [Mục đích + Ngày giờ đến + Số người + Tên & SĐT] (hoặc gọi (04) 9500 9600), shop sẽ giữ chỗ đẹp ngay ạ!',N'2026-11-30 13:26:01',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (108,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'🤖 [BigFood AI] BigFood thành thật xin lỗi Quang Huy vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 13:26:01',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (109,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'tôi muốn đánh giá',N'2026-11-30 13:26:01',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (110,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Quang Huy rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 13:26:01',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (111,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'5 sao phục vụ',N'2026-11-30 13:26:49',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (112,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Quang Huy rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Phục vụ & CSKH). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 13:26:50',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (113,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'5 sao không gian',N'2026-11-30 13:27:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (114,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Quang Huy rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Không gian & Vận hành). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 13:27:13',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (115,1,N'Facebook',N'3030******886',N'Quang Huy',N'INBOUND',N'5 sao salad trộn',N'2026-11-30 13:27:29',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (116,1,N'Facebook',N'3030******886',N'Quang Huy',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Quang Huy rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Bếp & An toàn thực phẩm). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 13:27:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (117,3,N'Telegram',N'5970******380',N'Huy Dang',N'INBOUND',N'/danhgia',N'2026-11-30 14:57:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (118,3,N'Telegram',N'5970******380',N'Huy Dang',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Huy Dang rất nhiều ạ! Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 14:57:30',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (119,3,N'Telegram',N'5970******380',N'Huy Dang',N'OUTBOUND',N'[BigFood Restaurant] ⭐ Bạn đã chọn 5 sao cho BigFood! Hãy nhắn cảm nhận của bạn về món ăn, phục vụ hoặc không gian để gửi đánh giá cho BigFood theo mẫu nhé (hoặc bấm nút bên dưới để gửi nhanh luôn ạ):',N'2026-11-30 14:57:34',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (120,3,N'Telegram',N'5970******380',N'Huy Dang',N'INBOUND',N'Đồ ăn ngon và nhân viên phục vụ nhanh',N'2026-11-30 14:57:54',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (121,3,N'Telegram',N'5970******380',N'Huy Dang',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Huy Dang rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Phục vụ & CSKH). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 14:57:55',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (122,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'INBOUND',N'/start',N'2026-11-30 15:18:43',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (123,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'OUTBOUND',N'[BigFood Restaurant] Xin chào :3 (@meomaybe04)! Chào mừng bạn đến với Bot chăm sóc khách hàng BigFood. • Bấm nút bên dưới để gửi đánh giá 1–5 sao (hỗ trợ cả 4.5 sao) • Hoặc dùng nhanh lệnh: /danhgia • /menu • /datban • /diachi ạ!',N'2026-11-30 15:18:43',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (124,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'INBOUND',N'/danhgia',N'2026-11-30 15:18:56',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (125,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn :3 (@meomaybe04) rất nhiều ạ! Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 15:18:56',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (126,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'OUTBOUND',N'[BigFood Restaurant] ⭐ Bạn đã chọn 5 sao cho BigFood! Hãy nhắn cảm nhận của bạn về món ăn, phục vụ hoặc không gian để gửi đánh giá cho BigFood theo mẫu nhé (hoặc bấm nút bên dưới để gửi nhanh luôn ạ):',N'2026-11-30 15:19:10',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (127,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'INBOUND',N'món ăn ngon phục vụ tốt',N'2026-11-30 15:19:27',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (128,3,N'Telegram',N'5102******489',N':3 (@meomaybe04)',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn :3 (@meomaybe04) rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Bếp & An toàn thực phẩm). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 15:19:28',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (129,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Hello',N'2026-11-30 15:25:42',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (130,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 15:25:43',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (131,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn hỏi địa chỉ',N'2026-11-30 15:36:01',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (132,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh! 📍 ĐỊA CHỈ: Số 128 Nguyễn Trãi, Thanh Xuân, Hà Nội (có bãi đậu xe máy & ô tô miễn phí trước quán).',N'2026-11-30 15:36:02',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (133,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Tôi muốn đặt 100 bàn',N'2026-11-30 15:36:15',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (134,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh! 📅 ĐẶT 100 BÀN (ĐOÀN LỚN / TIỆC): • Bạn đặt 100 bàn để tổ chức sự kiện gì ạ (tiệc sinh nhật, liên hoan công ty, họp lớp hay tiệc gia đình)? Để quán bố trí sảnh riêng, bàn ghép & trang trí phù hợp nhất! 📝 Hướng dẫn đặt 100 bàn: 1️⃣ Nhắn giúp shop: Mục đích tiệc + Ngày giờ đến + Số khách dự kiến 2️⃣ Chọn trước Set Menu / Combo Tiệc (ưu đãi giảm 10% cho đoàn từ 10 bàn) 3️⃣ Để lại Tên & SĐT để quản lý xác nhận giữ sảnh ngay ạ (Hotline: (04) 9500 9600).',N'2026-11-30 15:36:15',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (135,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'T muốn đánh giá',N'2026-11-30 15:43:21',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (136,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Phú Thịnh rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 15:43:21',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (137,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'1 sao - quán bắt chờ quá lâu',N'2026-11-30 15:43:43',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (138,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh về trải nghiệm chưa như ý (1 sao)! Phản ánh của bạn đã được chuyển khẩn tới bộ phận Phục vụ & CSKH để kiểm tra và hỗ trợ khắc phục ngay lập tức ạ.',N'2026-11-30 15:43:43',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (139,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'INBOUND',N'Hi',N'2026-11-30 21:39:46',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (140,1,N'Facebook',N'2923******646',N'Võ Đăng Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Võ Đăng Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 21:39:46',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (141,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Xin chào',N'2026-11-30 23:22:36',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (142,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Chào Phú Thịnh ạ! Bạn cần xem Menu, Địa chỉ, Giờ mở cửa, Đặt bàn hay Đặt ship cứ nhắn cho mình nhé!',N'2026-11-30 23:22:37',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (143,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'Tôi muốn đánh giá',N'2026-11-30 23:22:44',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (144,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Dạ cảm ơn Phú Thịnh rất nhiều ạ! BigFood rất mong nhận được đánh giá từ bạn. Bạn vui lòng gửi đánh giá cho BigFood theo mẫu: [Số sao 1-5 sao] + [Cảm nhận về món ăn, phục vụ hoặc không gian] Ví dụ: "5 sao - Pizza bò xào nóng giòn, nhân viên rất nhiệt tình!" ạ ⭐',N'2026-11-30 23:22:44',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (145,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'1 sao- pizza quá dở',N'2026-11-30 23:22:57',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (146,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh về trải nghiệm chưa như ý (1 sao)! Phản ánh của bạn đã được chuyển khẩn tới bộ phận Phục vụ & CSKH để kiểm tra và hỗ trợ khắc phục ngay lập tức ạ.',N'2026-11-30 23:22:58',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (147,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N't muốn thay đổi đánh giá thành 5 sao - pizza rất ngon',N'2026-11-30 23:23:16',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (148,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Phú Thịnh rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Bếp & An toàn thực phẩm). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-11-30 23:23:18',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (149,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'INBOUND',N'à không t đánh giá nhầm, t muốn đánh 1,5 sao thôi - pizza vẫn dở',N'2026-11-30 23:23:53',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (150,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Phú Thịnh về trải nghiệm chưa như ý (1.5 sao)! Phản ánh của bạn đã được chuyển khẩn tới bộ phận Phục vụ & CSKH để kiểm tra và hỗ trợ khắc phục ngay lập tức ạ.',N'2026-11-30 23:23:54',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (151,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'INBOUND',N'cc',N'2026-11-30 23:24:37',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (152,1,N'Facebook',N'2986******509',N'Nguyễn Thanh Long',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Thanh Long vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-11-30 23:24:38',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (153,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Dì',N'2026-12-01 07:36:17',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (154,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-12-01 07:36:18',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (155,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'ban muon dat ban hay sao a',N'2026-12-01 07:36:42',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (156,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'INBOUND',N'Khong',N'2026-12-01 07:36:55',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (157,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'[BigFood Restaurant] BigFood thành thật xin lỗi Nguyễn Quang Minh vì sự chậm trễ ạ! Bộ phận Phục vụ & CSKH đã tiếp nhận và đang ưu tiên xử lý đơn/bàn của bạn ngay lập tức.',N'2026-12-01 07:36:55',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (158,1,N'Facebook',N'2738******620',N'Nguyễn Quang Minh',N'OUTBOUND',N'bien',N'2026-12-01 07:37:03',1);
INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (159,1,N'Facebook',N'4087******715',N'Phú Thịnh',N'OUTBOUND',N'[BigFood Restaurant] Cảm ơn Phú Thịnh rất nhiều đã dành tặng 5 sao và lời nhận xét tuyệt vời cho BigFood! Đánh giá của bạn đã được ghi nhận vào hệ thống (Bộ phận Phục vụ & CSKH). Rất mong sớm được đón tiếp bạn lần tới ạ ❤️',N'2026-12-24 21:28:16',1);
INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES (N'<REDACTED_SESSION_TOKEN_1>',N'U01',N'admin',N'Nguyễn Hoàng Long',N'MANAGER',N'Ban Quản Lý',1798719127);
INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES (N'<REDACTED_SESSION_TOKEN_2>',N'U01',N'admin',N'Nguyễn Hoàng Long',N'MANAGER',N'Ban Quản Lý',1798719194);
INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES (N'<REDACTED_SESSION_TOKEN_3>',N'U01',N'admin',N'Nguyễn Hoàng Long',N'MANAGER',N'Ban Quản Lý',1798727345);
INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES (N'<REDACTED_SESSION_TOKEN_4>',N'U09',N'vodangthinh',N'Võ Đăng Thịnh',N'MANAGER',N'Ban Quản Lý',1798726478);
GO
