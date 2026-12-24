param(
    [string]$ServerInstance = "",
    [string]$DatabaseName = "BigFoodDB"
)

$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$ProjectDir = Split-Path -Parent $PSScriptRoot
$DataDir = Join-Path $ProjectDir "data"
$SchemaFile = Join-Path $PSScriptRoot "bigfood_schema_sql2025.sql"
$DumpFile = Join-Path $PSScriptRoot "bigfood_full_dump_sql2025.sql"

if ([string]::IsNullOrWhiteSpace($ServerInstance)) {
    $candidates = @(".\SQLEXPRESS02", ".\SQLEXPRESS", ".\SQLEXPRESS01", "localhost", "(local)")
    $svcs = Get-Service -Name "MSSQL*" -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq "Running" }
    foreach ($svc in $svcs) {
        if ($svc.Name -eq "MSSQLSERVER") { $candidates = @("localhost") + $candidates }
        elseif ($svc.Name -like "MSSQL$*") {
            $inst = ".\" + $svc.Name.Substring(6)
            if ($candidates -notcontains $inst) { $candidates += $inst }
        }
    }
    foreach ($cand in ($candidates | Select-Object -Unique)) {
        try {
            $testConn = New-Object System.Data.SqlClient.SqlConnection("Server=$cand;Database=master;Integrated Security=True;TrustServerCertificate=True;Connect Timeout=3;")
            $testConn.Open()
            $testConn.Close()
            $ServerInstance = $cand
            break
        } catch {}
    }
    if ([string]::IsNullOrWhiteSpace($ServerInstance)) {
        throw "Khong tim thay SQL Server dang chay! Hay cai SQL Server Express hoac truyen -ServerInstance 'TEN_SERVER'."
    }
}

Write-Host "[BigFood SQL 2025] Connected to $ServerInstance ..." -ForegroundColor Cyan

function Execute-SqlScriptFile {
    param(
        [string]$ConnectionString,
        [string]$FilePath
    )
    $sqlText = Get-Content -LiteralPath $FilePath -Raw -Encoding UTF8
    $batches = [System.Text.RegularExpressions.Regex]::Split($sqlText, "(?im)^\s*GO\s*$")
    $conn = New-Object System.Data.SqlClient.SqlConnection($ConnectionString)
    $conn.Open()
    try {
        foreach ($batch in $batches) {
            $trimmed = $batch.Trim()
            if ($trimmed.Length -eq 0) { continue }
            $cmd = $conn.CreateCommand()
            $cmd.CommandText = $trimmed
            $cmd.CommandTimeout = 60
            [void]$cmd.ExecuteNonQuery()
        }
    } finally {
        $conn.Close()
    }
}

function Sql-Str {
    param([object]$Val)
    if ($null -eq $Val) { return "NULL" }
    $s = [string]$Val
    return "N'" + $s.Replace("'", "''") + "'"
}

function Sql-NullStr {
    param([object]$Val)
    if ($null -eq $Val -or [string]::IsNullOrWhiteSpace([string]$Val)) { return "NULL" }
    return Sql-Str $Val
}

function Sql-Int {
    param([object]$Val)
    if ($null -eq $Val -or [string]::IsNullOrWhiteSpace([string]$Val)) { return "0" }
    return [string]([long]$Val)
}

function Sql-Dec {
    param([object]$Val)
    if ($null -eq $Val -or [string]::IsNullOrWhiteSpace([string]$Val)) { return "0.0" }
    return ([double]$Val).ToString([System.Globalization.CultureInfo]::InvariantCulture)
}

# 1. Deploy Database, Tables, Views, Stored Procedure
$masterConnStr = "Server=$ServerInstance;Database=master;Integrated Security=True;TrustServerCertificate=True;"
Execute-SqlScriptFile -ConnectionString $masterConnStr -FilePath $SchemaFile
Write-Host "[OK] Schema, Views, and Stored Procedure deployed to [$DatabaseName]." -ForegroundColor Green

# 2. Load all 8 CSV files (UTF-8)
$users    = Import-Csv -LiteralPath (Join-Path $DataDir "users.csv") -Encoding UTF8
$shifts   = Import-Csv -LiteralPath (Join-Path $DataDir "shift_logs.csv") -Encoding UTF8
$reviews  = Import-Csv -LiteralPath (Join-Path $DataDir "social_reviews.csv") -Encoding UTF8
$penalties= Import-Csv -LiteralPath (Join-Path $DataDir "penalty_logs.csv") -Encoding UTF8
$menu     = Import-Csv -LiteralPath (Join-Path $DataDir "menu.csv") -Encoding UTF8
$fanpages = Import-Csv -LiteralPath (Join-Path $DataDir "fanpages.csv") -Encoding UTF8
$messages = Import-Csv -LiteralPath (Join-Path $DataDir "messages.csv") -Encoding UTF8
$sessions = Import-Csv -LiteralPath (Join-Path $DataDir "sessions.csv") -Encoding UTF8

# Build dump lines for standalone .sql deliverable
$dumpLines = New-Object System.Collections.Generic.List[string]
$dumpLines.Add((Get-Content -LiteralPath $SchemaFile -Raw -Encoding UTF8))
$dumpLines.Add("")
$dumpLines.Add("-- ============================================================================")
$dumpLines.Add("-- DATA IMPORT (Generated from data/*.csv on " + (Get-Date -Format "yyyy-MM-dd HH:mm:ss") + ")")
$dumpLines.Add("-- ============================================================================")
$dumpLines.Add("USE [$DatabaseName];")
$dumpLines.Add("GO")
$dumpLines.Add("DELETE FROM dbo.Sessions;")
$dumpLines.Add("DELETE FROM dbo.Messages;")
$dumpLines.Add("DELETE FROM dbo.PenaltyLogs;")
$dumpLines.Add("DELETE FROM dbo.ShiftLogs;")
$dumpLines.Add("DELETE FROM dbo.SocialReviews;")
$dumpLines.Add("DELETE FROM dbo.Fanpages;")
$dumpLines.Add("DELETE FROM dbo.Menu;")
$dumpLines.Add("DELETE FROM dbo.Users;")
$dumpLines.Add("DBCC CHECKIDENT ('dbo.ShiftLogs', RESEED, 0);")
$dumpLines.Add("GO")

# 3. Transactional load into BigFoodDB
$dbConnStr = "Server=$ServerInstance;Database=$DatabaseName;Integrated Security=True;TrustServerCertificate=True;"
$conn = New-Object System.Data.SqlClient.SqlConnection($dbConnStr)
$conn.Open()
$tx = $conn.BeginTransaction()

try {
    $clearCmd = $conn.CreateCommand()
    $clearCmd.Transaction = $tx
    $clearCmd.CommandText = @"
DELETE FROM dbo.Sessions;
DELETE FROM dbo.Messages;
DELETE FROM dbo.PenaltyLogs;
DELETE FROM dbo.ShiftLogs;
DELETE FROM dbo.SocialReviews;
DELETE FROM dbo.Fanpages;
DELETE FROM dbo.Menu;
DELETE FROM dbo.Users;
DBCC CHECKIDENT ('dbo.ShiftLogs', RESEED, 0);
"@
    [void]$clearCmd.ExecuteNonQuery()

    # Insert Users
    foreach ($u in $users) {
        if ([string]::IsNullOrWhiteSpace($u.user_id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8,@p9,@p10,@p11,@p12,@p13)"
        [void]$cmd.Parameters.AddWithValue("@p1", $u.user_id)
        [void]$cmd.Parameters.AddWithValue("@p2", $u.username)
        [void]$cmd.Parameters.AddWithValue("@p3", $u.password)
        [void]$cmd.Parameters.AddWithValue("@p4", $u.full_name)
        [void]$cmd.Parameters.AddWithValue("@p5", $u.role)
        [void]$cmd.Parameters.AddWithValue("@p6", $u.department)
        [void]$cmd.Parameters.AddWithValue("@p7", $u.position)
        [void]$cmd.Parameters.AddWithValue("@p8", $u.employment_type)
        [void]$cmd.Parameters.AddWithValue("@p9", [long]$u.base_salary)
        [void]$cmd.Parameters.AddWithValue("@p10", [long]$u.hourly_rate)
        [void]$cmd.Parameters.AddWithValue("@p11", [int]$u.worked_hours)
        [void]$cmd.Parameters.AddWithValue("@p12", [int]$u.positive_points)
        [void]$cmd.Parameters.AddWithValue("@p13", [string]$u.specialty)
        [void]$cmd.ExecuteNonQuery()

        $safePass = "<REDACTED_PASSWORD>"
        $dumpLines.Add("INSERT INTO dbo.Users (user_id,username,password,full_name,role,department,position,employment_type,base_salary,hourly_rate,worked_hours,positive_points,specialty) VALUES ($(Sql-Str $u.user_id),$(Sql-Str $u.username),$(Sql-Str $safePass),$(Sql-Str $u.full_name),$(Sql-Str $u.role),$(Sql-Str $u.department),$(Sql-Str $u.position),$(Sql-Str $u.employment_type),$(Sql-Int $u.base_salary),$(Sql-Int $u.hourly_rate),$(Sql-Int $u.worked_hours),$(Sql-Int $u.positive_points),$(Sql-Str $u.specialty));")
    }

    # Insert ShiftLogs
    foreach ($s in $shifts) {
        if ([string]::IsNullOrWhiteSpace($s.date)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8)"
        [void]$cmd.Parameters.AddWithValue("@p1", [datetime]::Parse($s.date))
        [void]$cmd.Parameters.AddWithValue("@p2", $s.shift)
        [void]$cmd.Parameters.AddWithValue("@p3", $s.table_id)
        [void]$cmd.Parameters.AddWithValue("@p4", $(if ($s.waiter_id) { $s.waiter_id } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p5", [string]$s.chef_ids)
        [void]$cmd.Parameters.AddWithValue("@p6", [string]$s.ops_ids)
        [void]$cmd.Parameters.AddWithValue("@p7", $(if ($s.cashier_id) { $s.cashier_id } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p8", $(if ($s.booking_id) { $s.booking_id } else { [DBNull]::Value }))
        [void]$cmd.ExecuteNonQuery()

        $dumpLines.Add("INSERT INTO dbo.ShiftLogs (shift_date,shift_name,table_id,waiter_id,chef_ids,ops_ids,cashier_id,booking_id) VALUES ($(Sql-Str $s.date),$(Sql-Str $s.shift),$(Sql-Str $s.table_id),$(Sql-NullStr $s.waiter_id),$(Sql-Str $s.chef_ids),$(Sql-Str $s.ops_ids),$(Sql-NullStr $s.cashier_id),$(Sql-NullStr $s.booking_id));")
    }

    # Insert SocialReviews
    foreach ($r in $reviews) {
        if ([string]::IsNullOrWhiteSpace($r.id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8,@p9,@p10,@p11,@p12,@p13,@p14)"
        [void]$cmd.Parameters.AddWithValue("@p1", [int]$r.id)
        [void]$cmd.Parameters.AddWithValue("@p2", $r.platform)
        [void]$cmd.Parameters.AddWithValue("@p3", $r.post_type)
        [void]$cmd.Parameters.AddWithValue("@p4", [decimal]::Parse($r.star_rating, [System.Globalization.CultureInfo]::InvariantCulture))
        [void]$cmd.Parameters.AddWithValue("@p5", $r.content)
        [void]$cmd.Parameters.AddWithValue("@p6", [string]$r.hashtags)
        [void]$cmd.Parameters.AddWithValue("@p7", $(if ($r.created_at) { [datetime]::Parse($r.created_at) } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p8", $(if ($r.review_date) { [datetime]::Parse($r.review_date) } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p9", [string]$r.table_id)
        [void]$cmd.Parameters.AddWithValue("@p10", [string]$r.dish_name)
        [void]$cmd.Parameters.AddWithValue("@p11", [string]$r.assigned_user_ids)
        [void]$cmd.Parameters.AddWithValue("@p12", ([int]$r.is_urgent -ne 0))
        [void]$cmd.Parameters.AddWithValue("@p13", $(if ($r.staff_status) { $r.staff_status } else { "UNREAD" }))
        [void]$cmd.Parameters.AddWithValue("@p14", [string]$r.staff_note)
        [void]$cmd.ExecuteNonQuery()

        $dumpLines.Add("INSERT INTO dbo.SocialReviews (review_id,platform,post_type,star_rating,content,hashtags,created_at,review_date,table_id,dish_name,assigned_user_ids,is_urgent,staff_status,staff_note) VALUES ($(Sql-Int $r.id),$(Sql-Str $r.platform),$(Sql-Str $r.post_type),$(Sql-Dec $r.star_rating),$(Sql-Str $r.content),$(Sql-Str $r.hashtags),$(Sql-NullStr $r.created_at),$(Sql-NullStr $r.review_date),$(Sql-Str $r.table_id),$(Sql-Str $r.dish_name),$(Sql-Str $r.assigned_user_ids),$(Sql-Int $r.is_urgent),$(Sql-Str $r.staff_status),$(Sql-Str $r.staff_note));")
    }

    # Insert PenaltyLogs
    foreach ($p in $penalties) {
        if ([string]::IsNullOrWhiteSpace($p.log_id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8,@p9,@p10)"
        [void]$cmd.Parameters.AddWithValue("@p1", [int]$p.log_id)
        [void]$cmd.Parameters.AddWithValue("@p2", [int]$p.review_id)
        [void]$cmd.Parameters.AddWithValue("@p3", $p.user_id)
        [void]$cmd.Parameters.AddWithValue("@p4", $(if ($p.date) { [datetime]::Parse($p.date) } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p5", [decimal]::Parse($p.rating, [System.Globalization.CultureInfo]::InvariantCulture))
        [void]$cmd.Parameters.AddWithValue("@p6", $p.severity_level)
        [void]$cmd.Parameters.AddWithValue("@p7", [int]$p.points_delta)
        [void]$cmd.Parameters.AddWithValue("@p8", [long]$p.salary_deduction)
        [void]$cmd.Parameters.AddWithValue("@p9", [string]$p.reason)
        [void]$cmd.Parameters.AddWithValue("@p10", $p.status)
        [void]$cmd.ExecuteNonQuery()

        $dumpLines.Add("INSERT INTO dbo.PenaltyLogs (log_id,review_id,user_id,penalty_date,rating,severity_level,points_delta,salary_deduction,reason,status) VALUES ($(Sql-Int $p.log_id),$(Sql-Int $p.review_id),$(Sql-Str $p.user_id),$(Sql-NullStr $p.date),$(Sql-Dec $p.rating),$(Sql-Str $p.severity_level),$(Sql-Int $p.points_delta),$(Sql-Int $p.salary_deduction),$(Sql-Str $p.reason),$(Sql-Str $p.status));")
    }

    # Insert Menu
    foreach ($m in $menu) {
        if ([string]::IsNullOrWhiteSpace($m.item_id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7)"
        [void]$cmd.Parameters.AddWithValue("@p1", $m.item_id)
        [void]$cmd.Parameters.AddWithValue("@p2", $m.category)
        [void]$cmd.Parameters.AddWithValue("@p3", $m.name)
        [void]$cmd.Parameters.AddWithValue("@p4", [string]$m.unit)
        [void]$cmd.Parameters.AddWithValue("@p5", [long]$m.price_vnd)
        [void]$cmd.Parameters.AddWithValue("@p6", [string]$m.price_display)
        [void]$cmd.Parameters.AddWithValue("@p7", ([int]$m.is_available -ne 0))
        [void]$cmd.ExecuteNonQuery()

        $dumpLines.Add("INSERT INTO dbo.Menu (item_id,category,name,unit,price_vnd,price_display,is_available) VALUES ($(Sql-Str $m.item_id),$(Sql-Str $m.category),$(Sql-Str $m.name),$(Sql-Str $m.unit),$(Sql-Int $m.price_vnd),$(Sql-Str $m.price_display),$(Sql-Int $m.is_available));")
    }

    # Insert Fanpages
    foreach ($f in $fanpages) {
        if ([string]::IsNullOrWhiteSpace($f.id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.Fanpages (fanpage_id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8,@p9,@p10)"
        [void]$cmd.Parameters.AddWithValue("@p1", [int]$f.id)
        [void]$cmd.Parameters.AddWithValue("@p2", $f.platform)
        [void]$cmd.Parameters.AddWithValue("@p3", $f.page_name)
        [void]$cmd.Parameters.AddWithValue("@p4", [string]$f.page_handle)
        [void]$cmd.Parameters.AddWithValue("@p5", [string]$f.category_desc)
        [void]$cmd.Parameters.AddWithValue("@p6", [string]$f.welcome_msg)
        [void]$cmd.Parameters.AddWithValue("@p7", [string]$f.external_page_id)
        [void]$cmd.Parameters.AddWithValue("@p8", [string]$f.verify_token)
        [void]$cmd.Parameters.AddWithValue("@p9", [string]$f.access_token)
        [void]$cmd.Parameters.AddWithValue("@p10", ([int]$f.is_active -ne 0))
        [void]$cmd.ExecuteNonQuery()

        $safeToken = if ([string]::IsNullOrWhiteSpace($f.access_token)) { "" } else { "<REDACTED_TOKEN>" }
        $dumpLines.Add("INSERT INTO dbo.Fanpages (fanpage_id,platform,page_name,page_handle,category_desc,welcome_msg,external_page_id,verify_token,access_token,is_active) VALUES ($(Sql-Int $f.id),$(Sql-Str $f.platform),$(Sql-Str $f.page_name),$(Sql-Str $f.page_handle),$(Sql-Str $f.category_desc),$(Sql-Str $f.welcome_msg),$(Sql-Str $f.external_page_id),$(Sql-Str $f.verify_token),$(Sql-Str $safeToken),$(Sql-Int $f.is_active));")
    }

    # Insert Messages
    foreach ($msg in $messages) {
        if ([string]::IsNullOrWhiteSpace($msg.id)) { continue }
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7,@p8,@p9)"
        [void]$cmd.Parameters.AddWithValue("@p1", [int]$msg.id)
        [void]$cmd.Parameters.AddWithValue("@p2", [int]$msg.fanpage_id)
        [void]$cmd.Parameters.AddWithValue("@p3", $msg.platform)
        [void]$cmd.Parameters.AddWithValue("@p4", $msg.sender_id)
        [void]$cmd.Parameters.AddWithValue("@p5", [string]$msg.sender_name)
        [void]$cmd.Parameters.AddWithValue("@p6", $msg.direction)
        [void]$cmd.Parameters.AddWithValue("@p7", [string]$msg.message_text)
        [void]$cmd.Parameters.AddWithValue("@p8", $(if ($msg.created_at) { [datetime]::Parse($msg.created_at) } else { [DBNull]::Value }))
        [void]$cmd.Parameters.AddWithValue("@p9", ([int]$msg.is_external_fb -ne 0))
        [void]$cmd.ExecuteNonQuery()

        $safeSenderId = if ($msg.sender_id -and $msg.sender_id.Length -gt 7) { $msg.sender_id.Substring(0,4) + "******" + $msg.sender_id.Substring($msg.sender_id.Length-3) } else { $msg.sender_id }
        $dumpLines.Add("INSERT INTO dbo.Messages (message_id,fanpage_id,platform,sender_id,sender_name,direction,message_text,created_at,is_external_fb) VALUES ($(Sql-Int $msg.id),$(Sql-Int $msg.fanpage_id),$(Sql-Str $msg.platform),$(Sql-Str $safeSenderId),$(Sql-Str $msg.sender_name),$(Sql-Str $msg.direction),$(Sql-Str $msg.message_text),$(Sql-NullStr $msg.created_at),$(Sql-Int $msg.is_external_fb));")
    }

    # Insert Sessions (only for valid existing user_id)
    $validUserIds = @{}
    foreach ($u in $users) { if ($u.user_id) { $validUserIds[$u.user_id] = $true } }
    $sesIdx = 0
    foreach ($ses in $sessions) {
        if ([string]::IsNullOrWhiteSpace($ses.token) -or -not $validUserIds.ContainsKey($ses.user_id)) { continue }
        $sesIdx++
        $cmd = $conn.CreateCommand()
        $cmd.Transaction = $tx
        $cmd.CommandText = "INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES (@p1,@p2,@p3,@p4,@p5,@p6,@p7)"
        [void]$cmd.Parameters.AddWithValue("@p1", $ses.token)
        [void]$cmd.Parameters.AddWithValue("@p2", $ses.user_id)
        [void]$cmd.Parameters.AddWithValue("@p3", $ses.username)
        [void]$cmd.Parameters.AddWithValue("@p4", $ses.full_name)
        [void]$cmd.Parameters.AddWithValue("@p5", $ses.role)
        [void]$cmd.Parameters.AddWithValue("@p6", [string]$ses.department)
        [void]$cmd.Parameters.AddWithValue("@p7", [long]$ses.expires_at)
        [void]$cmd.ExecuteNonQuery()

        $safeSesToken = "<REDACTED_SESSION_TOKEN_$sesIdx>"
        $dumpLines.Add("INSERT INTO dbo.Sessions (token,user_id,username,full_name,role,department,expires_at) VALUES ($(Sql-Str $safeSesToken),$(Sql-Str $ses.user_id),$(Sql-Str $ses.username),$(Sql-Str $ses.full_name),$(Sql-Str $ses.role),$(Sql-Str $ses.department),$(Sql-Int $ses.expires_at));")
    }

    $tx.Commit()
    $dumpLines.Add("GO")
    [System.IO.File]::WriteAllLines($DumpFile, $dumpLines, (New-Object System.Text.UTF8Encoding($true)))

    Write-Host "[SUCCESS] All 8 tables synced to SQL Server 2025 ($ServerInstance -> $DatabaseName)." -ForegroundColor Green
    Write-Host "[SUCCESS] Exported standalone SQL script: $DumpFile" -ForegroundColor Green
} catch {
    $tx.Rollback()
    throw
} finally {
    $conn.Close()
}
