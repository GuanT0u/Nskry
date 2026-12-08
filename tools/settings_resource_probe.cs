using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

public static class SettingsResourceProbe
{
    [ComImport, Guid("618736E0-3C3D-11CF-810C-00AA00389B71"),
        InterfaceType(ComInterfaceType.InterfaceIsIDispatch)]
    interface MenuAccessible
    {
        [DispId(-5001)] int ChildCount { get; }
        [DispId(-5018)] void Invoke([MarshalAs(UnmanagedType.Struct)] object child);
        [DispId(-5015)] void Location(out int left, out int top, out int width, out int height,
            [MarshalAs(UnmanagedType.Struct)] object child);
        [DispId(-5003), System.Runtime.CompilerServices.IndexerName("accName")]
        string this[[MarshalAs(UnmanagedType.Struct)] object child] { get; }
    }

    [StructLayout(LayoutKind.Sequential)]
    struct Memory
    {
        public uint Size, PageFaults;
        public UIntPtr PeakWorkingSet, WorkingSet, PeakPagedPool, PagedPool, PeakNonPagedPool,
            NonPagedPool, Pagefile, PeakPagefile, PrivateUsage, PrivateWorkingSet;
        public ulong SharedCommit;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct Entry
    {
        public uint Size, Usage, Pid;
        public UIntPtr Heap;
        public uint ModuleId, Threads, ParentPid;
        public int Priority;
        public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string Name;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct Point { public int X, Y; }

    [StructLayout(LayoutKind.Sequential)]
    struct Rect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    struct MouseInput
    {
        public int X, Y;
        public uint Data, Flags, Time;
        public UIntPtr ExtraInfo;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct Input
    {
        public uint Type;
        public MouseInput Mouse;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct ScrollInfo
    {
        public uint Size, Mask;
        public int Minimum, Maximum;
        public uint Page;
        public int Position, TrackPosition;
    }

    delegate bool EnumCallback(IntPtr window, IntPtr unused);
    [DllImport("oleacc.dll")] static extern int AccessibleObjectFromWindow(
        IntPtr window, uint objectId, in Guid iid, out MenuAccessible menu);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint pid);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool Process32FirstW(IntPtr snapshot, ref Entry entry);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool Process32NextW(IntPtr snapshot, ref Entry entry);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll", SetLastError = true)] static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetExitCodeProcess(IntPtr handle, out uint code);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetProcessHandleCount(IntPtr handle, out uint count);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetProcessTimes(IntPtr handle,
        out long creation, out long exit, out long kernel, out long user);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool K32GetProcessMemoryInfo(
        IntPtr handle, ref Memory counters, uint size);
    [DllImport("user32.dll")] static extern uint GetGuiResources(IntPtr handle, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowEx(
        IntPtr parent, IntPtr after, string type, string caption);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumCallback callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr window, System.Text.StringBuilder name, int count);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr window, System.Text.StringBuilder name, int count);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint owner);
    [DllImport("user32.dll")] static extern bool ScreenToClient(IntPtr window, ref Point point);
    [DllImport("user32.dll")] static extern uint GetMenuItemID(IntPtr menu, int position);
    [DllImport("user32.dll")] static extern bool GetMenuItemRect(IntPtr window, IntPtr menu, uint position, out Rect bounds);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern uint SendInput(uint count, Input[] input, int size);
    [DllImport("user32.dll")] static extern bool GetScrollInfo(IntPtr window, int bar, ref ScrollInfo info);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(
        IntPtr window, uint message, IntPtr wparam, IntPtr lparam, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wparam, IntPtr lparam);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr window, int command);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr window, int id);

    public sealed class ProcessSample
    {
        public string Utc, Name, State;
        public uint Pid, ParentPid;
        public long CreationFileTime;
        public long CpuTime100ns;
        public uint Threads;
        public ulong PrivateWorkingSet, WorkingSet, PrivateCommit;
        public uint Handles, Gdi, User;
    }

    public sealed class ProcessExit
    {
        public uint Code;
        public double Milliseconds;
    }

    public sealed class ProcessWatch : IDisposable
    {
        IntPtr handle;
        public ProcessWatch(uint pid)
        {
            handle = OpenProcess(0x101000, false, pid);
            if (handle == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
        }

        public ProcessExit Wait(Stopwatch timer, uint timeout)
        {
            uint result = WaitForSingleObject(handle, timeout);
            if (result == 258) return null;
            uint code;
            if (result != 0 || !GetExitCodeProcess(handle, out code))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            return new ProcessExit { Code = code, Milliseconds = timer.Elapsed.TotalMilliseconds };
        }

        public void Dispose()
        {
            if (handle != IntPtr.Zero) CloseHandle(handle);
            handle = IntPtr.Zero;
        }
    }

    public static bool InvokeSettings(IntPtr window)
    {
        // Real menu tracking reads the system cursor position. Verify that
        // the Settings item belongs to the isolated Core before clicking.
        IntPtr menuHandle;
        Rect bounds;
        if (SendMessageTimeout(window, 0x01e1, IntPtr.Zero, IntPtr.Zero, 3, 200, out menuHandle) != IntPtr.Zero &&
            menuHandle != IntPtr.Zero && GetMenuItemID(menuHandle, 1) == 1003 &&
            GetMenuItemRect(IntPtr.Zero, menuHandle, 1, out bounds))
        {
            var point = new Point { X = (bounds.Left + bounds.Right) / 2, Y = (bounds.Top + bounds.Bottom) / 2 };
            Point original;
            if (WindowFromPoint(point) != window || !GetCursorPos(out original) || !SetCursorPos(point.X, point.Y)) return false;
            try
            {
                Point current;
                if (!GetCursorPos(out current) || current.X != point.X || current.Y != point.Y ||
                    WindowFromPoint(point) != window) return false;
                var click = new Input[] {
                    new Input { Mouse = new MouseInput { Flags = 2 } },
                    new Input { Mouse = new MouseInput { Flags = 4 } }
                };
                var sent = SendInput((uint)click.Length, click, Marshal.SizeOf<Input>());
                // Let the menu process the click before restoring the cursor.
                Thread.Sleep(65);
                return sent == (uint)click.Length;
            }
            finally
            {
                Point current;
                if (GetCursorPos(out current) && current.X == point.X && current.Y == point.Y)
                    SetCursorPos(original.X, original.Y);
            }
        }
        foreach (uint id in new uint[] { 0xfffffffc, 0xfffffffd })
        {
            MenuAccessible menu;
            Guid iid = typeof(MenuAccessible).GUID;
            if (AccessibleObjectFromWindow(window, id, in iid, out menu) != 0 || menu == null) continue;
            try
            {
                for (int i = 1; i <= menu.ChildCount; i++)
                {
                    string name = menu[i];
                    if (name == null || !name.StartsWith("Settings", StringComparison.Ordinal)) continue;
                    menu.Invoke(i);
                    return true;
                }
            }
            catch (COMException error)
            {
                // A popup's accessible object can go stale while Windows
                // opens or dismisses it. Retry with a fresh menu outside COM.
                if (error.HResult != unchecked((int)0x80020003) &&
                    error.HResult != unchecked((int)0x80010108) &&
                    error.HResult != unchecked((int)0x80004005)) throw;
            }
            finally { Marshal.ReleaseComObject(menu); }
        }
        return false;
    }

    public static IntPtr FindWindow(uint pid, bool messageOnly, string type, string caption)
    {
        if (string.IsNullOrEmpty(type)) type = null;
        if (string.IsNullOrEmpty(caption)) caption = null;
        IntPtr parent = messageOnly ? new IntPtr(-3) : IntPtr.Zero;
        IntPtr window = IntPtr.Zero;
        while ((window = FindWindowEx(parent, window, type, caption)) != IntPtr.Zero)
        {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == pid && (messageOnly || IsWindowVisible(window))) return window;
        }
        return IntPtr.Zero;
    }

    public static string DescribeWindows(uint pid)
    {
        var windows = new List<string>();
        IntPtr window = IntPtr.Zero;
        while ((window = FindWindowEx(IntPtr.Zero, window, null, null)) != IntPtr.Zero)
        {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != pid) continue;
            var name = new System.Text.StringBuilder(128);
            var title = new System.Text.StringBuilder(256);
            GetClassName(window, name, name.Capacity);
            GetWindowText(window, title, title.Capacity);
            windows.Add(name + " [" + title + "] visible=" + IsWindowVisible(window) + " tab=" + GetDlgItem(window, 100));
        }
        return String.Join(", ", windows);
    }

    public static IntPtr VisibleDescendant(IntPtr window, string className)
    {
        IntPtr found = IntPtr.Zero;
        EnumChildWindows(window, delegate(IntPtr child, IntPtr ignored) {
            var name = new System.Text.StringBuilder(128);
            GetClassName(child, name, name.Capacity);
            if (!IsWindowVisible(child) || name.ToString() != className) return true;
            found = child;
            return false;
        }, IntPtr.Zero);
        return found;
    }

    static void Send(IntPtr window, uint message, IntPtr wparam, IntPtr lparam)
    {
        IntPtr result;
        if (SendMessageTimeout(window, message, wparam, lparam, 3, 1500, out result) == IntPtr.Zero)
            throw new InvalidOperationException("Target window did not handle message 0x" + message.ToString("x"));
    }

    public static bool IsUncheckedButtonReady(IntPtr window)
    {
        IntPtr result;
        return window != IntPtr.Zero && IsWindowVisible(window) && IsWindowEnabled(window)
            && SendMessageTimeout(window, 0x00f0, IntPtr.Zero, IntPtr.Zero, 3, 100, out result) != IntPtr.Zero
            && result == IntPtr.Zero;
    }

    public static void ClickTab(IntPtr window, int index, string expectedTitle)
    {
        MenuAccessible tabs;
        Guid iid = typeof(MenuAccessible).GUID;
        if (AccessibleObjectFromWindow(window, 0xfffffffc, in iid, out tabs) != 0 || tabs == null)
            throw new InvalidOperationException("Native tab accessibility is unavailable.");
        int x, y, width, height;
        try
        {
            var child = index + 1;
            if (child > tabs.ChildCount || !String.Equals(tabs[child], expectedTitle, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Unexpected native tab layout at " + expectedTitle);
            tabs.Location(out x, out y, out width, out height, child);
        }
        finally { Marshal.ReleaseComObject(tabs); }
        if (width <= 0 || height <= 0) throw new InvalidOperationException("Native tab has no visible bounds.");
        var point = new Point { X = x + width / 2, Y = y + height / 2 };
        if (!ScreenToClient(window, ref point)) throw new Win32Exception();
        var pos = new IntPtr((point.Y << 16) | (point.X & 0xffff));
        Send(window, 0x201, new IntPtr(1), pos);
        Send(window, 0x202, IntPtr.Zero, pos);
    }

    public static int ScrollPosition(IntPtr window)
    {
        var info = new ScrollInfo { Size = (uint)Marshal.SizeOf<ScrollInfo>(), Mask = 4 };
        if (!GetScrollInfo(window, 1, ref info)) throw new Win32Exception();
        return info.Position;
    }

    public static void ScrollPage(IntPtr window, bool down)
    {
        Send(window, 0x115, new IntPtr(down ? 3 : 2), IntPtr.Zero);
    }

    public static Entry[] Snapshot()
    {
        IntPtr handle = CreateToolhelp32Snapshot(2, 0);
        if (handle == new IntPtr(-1)) throw new Win32Exception(Marshal.GetLastWin32Error());
        try
        {
            var entries = new List<Entry>();
            var entry = new Entry { Size = (uint)Marshal.SizeOf<Entry>() };
            if (!Process32FirstW(handle, ref entry)) throw new Win32Exception();
            do { entries.Add(entry); } while (Process32NextW(handle, ref entry));
            return entries.ToArray();
        }
        finally { CloseHandle(handle); }
    }

    public static Entry[] Descendants(uint pid, Entry[] entries)
    {
        var observed = new HashSet<uint> { pid };
        var tree = new List<Entry>();
        bool added;
        do
        {
            added = false;
            foreach (Entry item in entries)
            {
                if (!observed.Contains(item.ParentPid) || !observed.Add(item.Pid)) continue;
                tree.Add(item);
                added = true;
            }
        } while (added);
        return tree.ToArray();
    }

    static ProcessSample Read(Entry process)
    {
        var result = new ProcessSample { Utc = DateTime.UtcNow.ToString("o"), Pid = process.Pid,
            ParentPid = process.ParentPid, Name = process.Name, State = "unavailable", Threads = process.Threads };
        IntPtr handle = OpenProcess(0x410, false, process.Pid);
        if (handle == IntPtr.Zero) return result;
        try
        {
            var counters = new Memory { Size = (uint)Marshal.SizeOf<Memory>() };
            long creation, exit, kernel, user;
            if (GetProcessTimes(handle, out creation, out exit, out kernel, out user))
            {
                result.CreationFileTime = creation;
                result.CpuTime100ns = kernel + user;
            }
            if (!K32GetProcessMemoryInfo(handle, ref counters, counters.Size) ||
                !GetProcessHandleCount(handle, out result.Handles)) return result;
            result.State = "alive";
            result.WorkingSet = counters.WorkingSet.ToUInt64();
            result.PrivateWorkingSet = counters.PrivateWorkingSet.ToUInt64();
            result.PrivateCommit = counters.PrivateUsage.ToUInt64();
            result.Gdi = GetGuiResources(handle, 0);
            result.User = GetGuiResources(handle, 1);
            return result;
        }
        finally { CloseHandle(handle); }
    }

    public sealed class Collector
    {
        readonly uint core;
        readonly Dictionary<uint, Entry> initial = new Dictionary<uint, Entry>();
        // Track previously identified descendants even if their parent has since exited.
        readonly Dictionary<uint, long> known = new Dictionary<uint, long>();
        readonly object gate = new object();
        public Collector(uint corePid)
        {
            core = corePid;
            foreach (var entry in Snapshot()) initial.Add(entry.Pid, entry);
        }

        public ProcessSample[] Collect()
        {
            lock (gate)
            {
                Entry[] entries = Snapshot();
                var currentPids = new HashSet<uint>();
                foreach (var entry in entries) currentPids.Add(entry.Pid);
                var departed = new List<uint>();
                foreach (uint pid in initial.Keys)
                    if (!currentPids.Contains(pid)) departed.Add(pid);
                foreach (uint pid in departed) initial.Remove(pid);
                var tree = new Dictionary<uint, ProcessSample>();
                foreach (var item in entries)
                {
                    if (item.Pid == core || known.ContainsKey(item.Pid))
                    {
                        var sample = Read(item);
                        if (item.Pid == core || known[item.Pid] == sample.CreationFileTime)
                            tree.Add(item.Pid, sample);
                    }
                }
                foreach (var item in Descendants(core, entries))
                {
                    if (tree.ContainsKey(item.Pid) || !tree.TryGetValue(item.ParentPid, out var parent)) continue;
                    var sample = Read(item);
                    // Windows retains a numeric parent PID even after that PID is reused.
                    if (sample.CreationFileTime > 0 && sample.CreationFileTime < parent.CreationFileTime) continue;
                    if (sample.CreationFileTime == 0 && initial.TryGetValue(item.Pid, out var old) &&
                        item.ParentPid == old.ParentPid && item.Name == old.Name) continue;
                    tree.Add(item.Pid, sample);
                }
                foreach (var sample in tree.Values)
                    if (sample.CreationFileTime > 0) known[sample.Pid] = sample.CreationFileTime;
                var samples = new ProcessSample[tree.Count];
                tree.Values.CopyTo(samples, 0);
                return samples;
            }
        }
    }

    public sealed class OperationSampler : IDisposable
    {
        readonly Thread worker;
        readonly ManualResetEvent stop = new ManualResetEvent(false);
        readonly List<ProcessSample[]> groups = new List<ProcessSample[]>();
        Exception failure;

        public OperationSampler(Collector collector, int interval)
        {
            worker = new Thread(delegate() {
                try
                {
                    var timer = Stopwatch.StartNew();
                    long due = 0;
                    do
                    {
                        groups.Add(collector.Collect());
                        due += interval;
                    } while (!stop.WaitOne((int)Math.Max(0, due - timer.ElapsedMilliseconds)));
                }
                catch (Exception error) { failure = error; }
            });
            worker.IsBackground = true;
            worker.Start();
        }

        public ProcessSample[][] Finish()
        {
            stop.Set();
            worker.Join();
            if (failure != null) throw new InvalidOperationException("Operation sampling failed.", failure);
            return groups.ToArray();
        }

        public void Dispose()
        {
            stop.Set();
            worker.Join();
            stop.Dispose();
        }
    }
}
