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
