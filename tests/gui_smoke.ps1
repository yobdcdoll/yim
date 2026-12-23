#requires -Version 5.1
<#
.SYNOPSIS
  End-to-end desktop smoke test for YIM in Windows Notepad.
.DESCRIPTION
  Requires YIM to be built and registered (scripts\build.ps1, scripts\register.ps1) and an interactive desktop.
  The script opens a new Notepad tab for a temporary file, activates the YIM language profile, drives the keyboard
  with SendInput, reads the document back via UI Automation, saves screenshots and discards the test tab.
  It uses an isolated temporary YIM_DATA_DIR, so the real personal dictionary is never touched.
  WARNING: it takes over the foreground window/keyboard (SendInput), launches Notepad and
  presses PrtSc. It is DISABLED unless -AllowDesktopControl is passed; use it only on a
  dedicated test desktop/session, never while somebody is working on the machine.
.PARAMETER AllowDesktopControl
  Required opt-in switch acknowledging that the script controls the foreground keyboard/window.
.PARAMETER ArtifactDir
  Directory for gui_result.txt and shot_*.png (default: %TEMP%\yim_gui_smoke_artifacts).
.PARAMETER KeepWorkDir
  Keep the temporary data/log directory for debugging.
#>
param(
  [string]$ArtifactDir = "",
  [switch]$KeepWorkDir,
  [switch]$AllowDesktopControl
)

if (-not $AllowDesktopControl) {
  Write-Host "gui_smoke.ps1 controls the foreground window/keyboard and is disabled by default. Re-run with -AllowDesktopControl on a dedicated test desktop."
  exit 2
}

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
using System.Threading;
public static class NativeInput {
    [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)] public struct InputUnion { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public InputUnion U; }
    [DllImport("user32.dll", SetLastError=true)] static extern uint SendInput(uint nInputs, INPUT[] pInputs, int cbSize);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint uCode, uint uMapType);
    [DllImport("user32.dll")] static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int nIndex);
    public static void ForceForeground(IntPtr hwnd) {
        ShowWindow(hwnd, 9);
        keybd_event(0x12, 0, 0, UIntPtr.Zero);
        SetForegroundWindow(hwnd);
        keybd_event(0x12, 0, 2, UIntPtr.Zero);
        Thread.Sleep(200);
    }
    static void SendKey(ushort vk, uint flags) {
        INPUT[] a = new INPUT[1];
        a[0].type = 1;
        a[0].U.ki.wVk = vk;
        a[0].U.ki.wScan = (ushort)MapVirtualKey(vk, 0);
        a[0].U.ki.dwFlags = flags;
        if (SendInput(1, a, Marshal.SizeOf(typeof(INPUT))) != 1) throw new Exception("SendInput key failed: " + Marshal.GetLastWin32Error());
    }
    public static void KeyDown(ushort vk) { SendKey(vk, 0); }
    public static void KeyUp(ushort vk) { SendKey(vk, 2); }
    public static void Tap(ushort vk) { KeyDown(vk); Thread.Sleep(30); KeyUp(vk); Thread.Sleep(45); }
    public static void CtrlKey(ushort vk) { KeyDown(0x11); Thread.Sleep(30); Tap(vk); KeyUp(0x11); Thread.Sleep(80); }
    public static void TypeAscii(string s) {
        foreach (char c in s) {
            ushort vk;
            if (c >= 'a' && c <= 'z') vk = (ushort)(0x41 + (c - 'a'));
            else if (c >= '1' && c <= '9') vk = (ushort)(0x31 + (c - '1'));
            else if (c == '0') vk = 0x30;
            else if (c == ' ') vk = 0x20;
            else throw new ArgumentException("unsupported char " + c);
            Tap(vk);
        }
    }
    public static void TapShift() { Tap(0x10); }
    public static void ShiftTap(ushort vk) { KeyDown(0x10); Thread.Sleep(25); Tap(vk); KeyUp(0x10); Thread.Sleep(60); }
    public static void CtrlTap(ushort vk) { CtrlKey(vk); }
    public static void ClickAt(int x, int y) {
        int sw = GetSystemMetrics(0), sh = GetSystemMetrics(1);
        int nx = (int)((x * 65535.0) / (sw - 1)), ny = (int)((y * 65535.0) / (sh - 1));
        INPUT[] a = new INPUT[2];
        for (int i = 0; i < 2; i++) {
            a[i].type = 0;
            a[i].U.mi.dx = nx; a[i].U.mi.dy = ny;
            a[i].U.mi.dwFlags = 0x0001 | 0x8000 | (i == 0 ? 0x0002u : 0x0004u);
        }
        SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
        Thread.Sleep(150);
    }
}
"@

$ErrorActionPreference = "Stop"
try { [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false) } catch {}
$root = Split-Path -Parent $PSScriptRoot
$guid = [guid]::NewGuid().ToString("N").Substring(0, 8)
if (-not $ArtifactDir) { $ArtifactDir = Join-Path $env:TEMP "yim_gui_smoke_artifacts" }
New-Item -ItemType Directory -Force -Path $ArtifactDir | Out-Null
$ArtifactDir = (Resolve-Path $ArtifactDir).Path

$workDir = Join-Path $env:TEMP "yim_gui_smoke_$guid"
$dataDir = Join-Path $workDir "data"
$logDir = Join-Path $workDir "logs"
New-Item -ItemType Directory -Force -Path $workDir, $dataDir, $logDir | Out-Null
Copy-Item (Join-Path $root "data\base_dict.json") (Join-Path $dataDir "base_dict.json") -Force
Copy-Item (Join-Path $root "data\base_dict.tsv") (Join-Path $dataDir "base_dict.tsv") -Force
Copy-Item (Join-Path $root "data\hotwords.seed.json") (Join-Path $dataDir "hotwords.json") -Force

$testBase = "YIM_Smoke_$guid"
$testFile = Join-Path $workDir "$testBase.txt"
[System.IO.File]::WriteAllText($testFile, "")

# Isolated data/log dirs so the smoke test never touches the real personal dictionary.
$env:YIM_DATA_DIR = $dataDir
$env:YIM_LOG_DIR = $logDir
$env:YIM_VERBOSE_LOG = "1"

$tipctl = Join-Path $env:LOCALAPPDATA "YIM\bin\yim_tipctl.exe"
if (-not (Test-Path $tipctl)) { $tipctl = Join-Path $root "build\Release\yim_tipctl.exe" }
if (-not (Test-Path $tipctl)) { throw "yim_tipctl.exe not found. Build and register YIM first." }

$results = New-Object System.Collections.Generic.List[string]
$script:checks = 0
$script:failures = 0
function Note([string]$s) { $results.Add($s); Write-Output $s }
function Save-Results {
  [System.IO.File]::WriteAllLines((Join-Path $ArtifactDir "gui_result.txt"), $results, (New-Object System.Text.UTF8Encoding($false)))
}

function Close-NotepadGracefully($proc, $hwnd) {
  try {
    [NativeInput]::ForceForeground($hwnd)
    Start-Sleep -Milliseconds 200
    [NativeInput]::CtrlKey(0x57)  # Ctrl+W closes the test tab
    Start-Sleep -Milliseconds 900
    $rootElem = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
    $buttons = $rootElem.FindAll([System.Windows.Automation.TreeScope]::Descendants,
      (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)))
    foreach ($b in $buttons) {
      $n = [string]$b.Current.Name
      if ($n -match '不保存|Don.t save|Not save') {
        $inv = $b.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
        $inv.Invoke()
        Start-Sleep -Milliseconds 600
        return
      }
    }
    # Tab closed cleanly without prompt or dialog uses different buttons: close remaining process only if needed.
  } catch {}
}

$p = $null
$cleaned = $false
try {
  $starter = Start-Process -FilePath "$env:SystemRoot\System32\notepad.exe" -ArgumentList $testFile -PassThru
  for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 250
    $p = Get-Process | Where-Object { $_.ProcessName -match "notepad" -and $_.MainWindowHandle -ne 0 -and $_.MainWindowTitle -like "*$testBase*" } | Select-Object -First 1
    if ($p) { break }
  }
  if (-not $p) { Note "FAIL: no notepad window"; $script:failures++; exit 1 }
  $hwnd = $p.MainWindowHandle
  Note "notepad pid=$($p.Id) hwnd=$hwnd test=$guid"

  & $tipctl activate | Out-Null
  & $tipctl info | ForEach-Object { Note "INFO: $_" }
  [NativeInput]::ForceForeground($hwnd)
  Start-Sleep -Milliseconds 250
  $fg = [NativeInput]::GetForegroundWindow()
  Note "foreground match=$($fg -eq $hwnd)"

  $rootElem = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
  $doc = $rootElem.FindFirst([System.Windows.Automation.TreeScope]::Descendants,
    (New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Document)))
  if (-not $doc) { Note "FAIL: no document element"; exit 1 }
  $rect = $doc.Current.BoundingRectangle
  [NativeInput]::ClickAt([int]($rect.X + 120), [int]($rect.Y + 40))
  Start-Sleep -Milliseconds 300

  function Get-Text {
    param($docEl)
    $tp = $docEl.GetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern)
    return ($tp.DocumentRange.GetText(-1) -replace "`r","")
  }
  function Save-Shot {
    param([string]$path)
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $b.Size)
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
  }
  function Check([string]$label, [string]$actual, [string]$expected) {
    $script:checks++
    $ok = ($actual -eq $expected)
    $status = if ($ok) { "PASS" } else { "FAIL" }
    if (-not $ok) { $script:failures++ }
    Note ($status + ": " + $label + " | actual=[" + $actual + "] expected=[" + $expected + "]")
  }

  Check "initial-empty" (Get-Text $doc) ""

  # 1. composition + horizontal candidate bar
  [NativeInput]::TypeAscii("nihao")
  Start-Sleep -Milliseconds 600
  Check "compose-nihao" (Get-Text $doc) "nihao"
  Save-Shot (Join-Path $ArtifactDir "shot_candidates.png")

  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 500
  Check "space-commits-first" (Get-Text $doc) "你好"

  # 2. append after commit (caret position) + digit selection
  [NativeInput]::TypeAscii("shijie")
  Start-Sleep -Milliseconds 500
  Check "compose-after-commit" (Get-Text $doc) "你好shijie"
  [NativeInput]::Tap(0x31)
  Start-Sleep -Milliseconds 500
  Check "digit-1" (Get-Text $doc) "你好世界"

  # 3. select second candidate 拟好 -> personal dictionary +1000
  [NativeInput]::TypeAscii("nihao")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x32)
  Start-Sleep -Milliseconds 500
  Check "digit-2" (Get-Text $doc) "你好世界拟好"

  # 4. Shift tap toggles English; abc passes through
  [NativeInput]::TapShift()
  Start-Sleep -Milliseconds 250
  [NativeInput]::TypeAscii("abc")
  Start-Sleep -Milliseconds 400
  Check "english-mode" (Get-Text $doc) "你好世界拟好abc"

  # 5. Shift tap back to Chinese; Esc cancels composition
  [NativeInput]::TapShift()
  Start-Sleep -Milliseconds 250
  [NativeInput]::TypeAscii("zhongguo")
  Start-Sleep -Milliseconds 350
  Check "compose-zhongguo" (Get-Text $doc) "你好世界拟好abczhongguo"
  [NativeInput]::Tap(0x1B)
  Start-Sleep -Milliseconds 300
  Check "esc-cancels" (Get-Text $doc) "你好世界拟好abc"

  # 6. Backspace editing + Enter commits raw letters (Microsoft style), no candidates for zhonggo
  [NativeInput]::TypeAscii("zhonggu")
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x08)
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x4F)
  Start-Sleep -Milliseconds 350
  Check "backspace-edit" (Get-Text $doc) "你好世界拟好abczhonggo"
  [NativeInput]::Tap(0x0D)
  Start-Sleep -Milliseconds 350
  Check "enter-raw-commit" (Get-Text $doc) "你好世界拟好abczhonggo"

  # 7. phrase 提个建议
  [NativeInput]::TypeAscii("tigejianyi")
  Start-Sleep -Milliseconds 500
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 500
  Check "phrase-tigejianyi" (Get-Text $doc) "你好世界拟好abczhonggo提个建议"

  # 8. personal dictionary: pick second candidate 品饮 once, then it should rank first for "pinyin"
  [NativeInput]::TypeAscii("pinyin")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x32)
  Start-Sleep -Milliseconds 450
  Check "personal-pick-second" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮"
  [NativeInput]::TypeAscii("pinyin")
  Start-Sleep -Milliseconds 450
  Save-Shot (Join-Path $ArtifactDir "shot_candidates_personal.png")
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "personal-promotion" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮"

  # 9. paging (8 per page): n i -> PageDown (page 2) -> 8 selects the 8th candidate
  [NativeInput]::TypeAscii("ni")
  Start-Sleep -Milliseconds 450
  Check "compose-ni" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮ni"
  Save-Shot (Join-Path $ArtifactDir "shot_paging_page1.png")
  [NativeInput]::Tap(0x22)  # VK_NEXT (PageDown)
  Start-Sleep -Milliseconds 350
  Save-Shot (Join-Path $ArtifactDir "shot_paging_page2.png")
  [NativeInput]::Tap(0x38)  # '8' (8th candidate on page 2)
  Start-Sleep -Milliseconds 450
  Check "paging-digit" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵"

  # 10. paging + moving highlight: shi -> PageDown -> Down -> Space selects the 2nd candidate on page 2
  [NativeInput]::TypeAscii("shi")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x22)  # PageDown
  Start-Sleep -Milliseconds 250
  [NativeInput]::Tap(0x28)  # Down
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x20)  # Space
  Start-Sleep -Milliseconds 450
  Check "paging-arrow-commit" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵食"

  # 11. PageUp returns to first page: ni -> PageDown -> PageUp -> Space commits 鲵 (promoted by personal frequency after step 9)
  [NativeInput]::TypeAscii("ni")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x22)  # PageDown
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x21)  # PageUp
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x20)  # Space
  Start-Sleep -Milliseconds 450
  Check "pageup-commit" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵"

  # 12. Enter with candidates available commits raw letters (not the highlighted candidate)
  [NativeInput]::TypeAscii("zhongguo")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x0D)
  Start-Sleep -Milliseconds 450
  Check "enter-raw-with-candidates" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo"

  # 13. Down arrow + space selects second candidate
  [NativeInput]::TypeAscii("shijie")
  Start-Sleep -Milliseconds 300
  [NativeInput]::Tap(0x28)
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 500
  Check "arrow-select-second" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节"

  # 14. Chinese punctuation: comma while composing commits candidate and inserts full-width comma
  [NativeInput]::TypeAscii("women")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0xBC)  # VK_OEM_COMMA
  Start-Sleep -Milliseconds 450
  Check "punct-comma-after-commit" (Get-Text $doc) "你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，"

  [NativeInput]::Tap(0xBE)  # period
  Start-Sleep -Milliseconds 250
  [NativeInput]::Tap(0xBA)  # semicolon
  Start-Sleep -Milliseconds 250
  [NativeInput]::ShiftTap(0xBA)  # colon
  Start-Sleep -Milliseconds 250
  [NativeInput]::ShiftTap(0x31)  # !
  Start-Sleep -Milliseconds 250
  [NativeInput]::ShiftTap(0x39)  # (
  Start-Sleep -Milliseconds 250
  [NativeInput]::ShiftTap(0x30)  # )
  Start-Sleep -Milliseconds 250
  [NativeInput]::Tap(0xDE)  # single quote open
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0xDE)  # single quote close
  Start-Sleep -Milliseconds 200
  [NativeInput]::ShiftTap(0xDE)  # double quote open
  Start-Sleep -Milliseconds 200
  [NativeInput]::ShiftTap(0xDE)  # double quote close
  Start-Sleep -Milliseconds 200
  [NativeInput]::ShiftTap(0xBC)  # <
  Start-Sleep -Milliseconds 200
  [NativeInput]::ShiftTap(0xBE)  # >
  Start-Sleep -Milliseconds 200
  [NativeInput]::ShiftTap(0xBF)  # ?
  Start-Sleep -Milliseconds 300
  $quotes = [string][char]0x2018 + [char]0x2019 + [char]0x201C + [char]0x201D
  Check "punct-fullwidth" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？")

  # 15. Ctrl+. toggles English punctuation; toggle back to Chinese
  [NativeInput]::CtrlTap(0xBE)
  Start-Sleep -Milliseconds 300
  [NativeInput]::Tap(0xBC)
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0xBE)
  Start-Sleep -Milliseconds 200
  [NativeInput]::Tap(0xBA)
  Start-Sleep -Milliseconds 300
  [NativeInput]::CtrlTap(0xBE)
  Start-Sleep -Milliseconds 300
  [NativeInput]::Tap(0xBC)
  Start-Sleep -Milliseconds 350
  Check "punct-english-toggle" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，")

  # 16. Abbreviations (initials), mixed full-pinyin + initials, hotword shorthands
  [NativeInput]::TypeAscii("wsm")
  Start-Sleep -Milliseconds 450
  Save-Shot (Join-Path $ArtifactDir "shot_abbrev_wsm.png")
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "abbrev-wsm" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么")

  [NativeInput]::TypeAscii("nh")
  Start-Sleep -Milliseconds 450
  Save-Shot (Join-Path $ArtifactDir "shot_abbrev_nh.png")
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("nhao")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "abbrev-nh-nhao" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好")

  [NativeInput]::TypeAscii("weism")
  Start-Sleep -Milliseconds 450
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "mixed-weism" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好为什么")

  [NativeInput]::TypeAscii("nhm")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("zhg")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("zg")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "abbrev-nhm-zhg-zg" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好为什么你好吗中国中国")

  [NativeInput]::TypeAscii("bzd")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("zd")
  Start-Sleep -Milliseconds 350
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("zdjd")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  [NativeInput]::TypeAscii("bbql")
  Start-Sleep -Milliseconds 400
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "abbrev-bzd-zd-hotwords" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好为什么你好吗中国中国不知道知道尊嘟假嘟芭比Q了")

  # 17. Unknown input still shows a candidate bar with the raw letters as the only item
  [NativeInput]::TypeAscii("vvvvv")
  Start-Sleep -Milliseconds 500
  Save-Shot (Join-Path $ArtifactDir "shot_raw_fallback.png")
  [NativeInput]::Tap(0x20)
  Start-Sleep -Milliseconds 450
  Check "raw-fallback-space" (Get-Text $doc) ("你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好为什么你好吗中国中国不知道知道尊嘟假嘟芭比Q了vvvvv")

  # 18. "sm" now yields many candidates (large common-word dictionary); Esc cancels cleanly
  $textBase = "你好世界拟好abczhonggo提个建议品饮品饮鲵食鲵zhongguo使节我们，。；：！（）" + $quotes + "《》？,.;，为什么你好你好为什么你好吗中国中国不知道知道尊嘟假嘟芭比Q了vvvvv"
  [NativeInput]::TypeAscii("sm")
  Start-Sleep -Milliseconds 500
  Save-Shot (Join-Path $ArtifactDir "shot_sm.png")
  Check "sm-compose" (Get-Text $doc) ($textBase + "sm")
  [NativeInput]::Tap(0x1B)
  Start-Sleep -Milliseconds 350
  Check "sm-esc" (Get-Text $doc) $textBase

  # 19. kandao -> 看到; PrtSc while composing must not leave raw pinyin. Windows' screenshot
  # overlay may still take focus (TSF cannot block the OS hook); YIM then commits the
  # currently highlighted candidate on external termination instead of losing it.
  [NativeInput]::TypeAscii("kandao")
  Start-Sleep -Milliseconds 500
  Check "kandao-compose" (Get-Text $doc) ($textBase + "kandao")
  Save-Shot (Join-Path $ArtifactDir "shot_kandao.png")
  [NativeInput]::Tap(0x2C)  # VK_SNAPSHOT (Print Screen)
  Start-Sleep -Milliseconds 900
  if ([NativeInput]::GetForegroundWindow() -ne $hwnd) {
    [NativeInput]::Tap(0x1B)  # close the screenshot overlay
    Start-Sleep -Milliseconds 900
    [NativeInput]::ForceForeground($hwnd)
    Start-Sleep -Milliseconds 1200
  }
  $afterPrtsc = Get-Text $doc
  if ($afterPrtsc -eq ($textBase + "kandao")) {
    # No screenshot overlay took focus and composition survived: commit with Space.
    [NativeInput]::Tap(0x20)
    Start-Sleep -Milliseconds 500
    $afterPrtsc = Get-Text $doc
  }
  Check "prtsc-commits-candidate" $afterPrtsc ($textBase + "看到")
  Save-Shot (Join-Path $ArtifactDir "shot_final.png")

  Close-NotepadGracefully $p $hwnd
  $cleaned = $true
} finally {
  Save-Results
  if ($p -and -not $p.HasExited) {
    if (-not $cleaned) { Close-NotepadGracefully $p $hwnd }
  }
  Start-Sleep -Milliseconds 300
  if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
  if (-not $KeepWorkDir) { Remove-Item -Path $workDir -Recurse -Force -ErrorAction SilentlyContinue }
}
Write-Host ""
Write-Host ("Artifacts: {0}" -f $ArtifactDir)
Write-Host ("{0} checks, {1} failures" -f $script:checks, $script:failures)
if ($script:failures -gt 0) { exit 1 }
exit 0
