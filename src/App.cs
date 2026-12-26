using System;
using System.IO;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Forms=System.Windows.Forms;


partial class Panel {
    [DllImport("user32.dll")] static extern bool RegisterHotKey(IntPtr hwnd,int id,uint mods,uint key);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr hwnd,int id);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool AllowSetForegroundWindow(int processId);
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr hwnd,int attr,ref int value,int size);
    Forms.NotifyIcon tray;
    IntPtr handle;
    bool exiting;
    public string Shortcut;
    public void Init() {
        handle=new WindowInteropHelper(Win).EnsureHandle();
        InitOverlay();
        int dark=1;DwmSetWindowAttribute(handle,20,ref dark,4);
        keys = new Shortcuts(()=>Win.Dispatcher.BeginInvoke(new Action(Open)),
            ()=>Win.Dispatcher.BeginInvoke(new Action(TogglePanel)));
        Shortcut=keys.Primary?"Win + V":keys.Reserve?"Ctrl + Shift + F8":"Значок в трее";
        T("Shortcut").Text=Shortcut;
        tray=new Forms.NotifyIcon{Icon=System.Drawing.Icon.ExtractAssociatedIcon(Forms.Application.ExecutablePath),Text="Буфер обмена  •  "+Shortcut};
        tray.MouseClick+=(s,e)=>{if(e.Button==Forms.MouseButtons.Left)Open();};
        var menu=new Forms.ContextMenuStrip();
        menu.Items.Add("Буфер обмена     "+Shortcut,null,(s,e)=>Open());
        if(keys.Primary && keys.Reserve)menu.Items.Add("Также открыть     Ctrl + Shift + F8",null,(s,e)=>Open());
        menu.Items.Add("Стандартная история Windows",null,(s,e)=>Native());
        B("Native").Click+=(s,e)=>Native();
        var automatic=new Forms.ToolStripMenuItem("Запускать при входе в Windows");
        string link=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Startup),"ShotPanel.lnk");
        automatic.Checked=File.Exists(link);
        menu.Opening+=(s,e)=>automatic.Checked=File.Exists(link);
        automatic.Click+=(s,e)=>{
            try{
                if(File.Exists(link))File.Delete(link);
                else {
                    dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
                    dynamic shortcut=shell.CreateShortcut(link);
                    shortcut.TargetPath=Forms.Application.ExecutablePath;
                    shortcut.WorkingDirectory=Path.GetDirectoryName(Forms.Application.ExecutablePath);
                    shortcut.Arguments="--tray";
                    shortcut.Description="ShotPanel — буфер обмена";
                    shortcut.Save();
                }
                automatic.Checked=File.Exists(link);
            }catch{MessageBox.Show("Не удалось изменить настройку автозапуска.");}
        };
        menu.Items.Add(automatic);
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("Выход",null,(s,e)=>Exit());
        tray.ContextMenuStrip=menu;
        tray.Visible=true;
        Win.Closing+=(s,e)=>{if(!exiting){e.Cancel=true;if(!busy)Hide();}};
        Win.StateChanged+=(s,e)=>{if(Win.WindowState==WindowState.Minimized&&!busy)Hide();};
        var timer=new DispatcherTimer{Interval=TimeSpan.FromHours(1)};
        timer.Tick+=(s,e)=>Task.Run(()=>Files.Clean(Files.Root));
        timer.Start();
        Task.Run(()=>Files.Clean(Files.Root));
    }
    async void Native(){
        if(Win.IsVisible && !busy && selected.Items.Count==0) Hide();
        await Task.Delay(180);WinV.NativeHistory();
    }
    Shortcuts keys;
    sealed class Shortcuts : Forms.NativeWindow, IDisposable {
        public readonly bool Primary, Reserve;
        readonly Action show;
        readonly WinV mapping;
        public Shortcuts(Action open, Action toggle) {
            show=open;
            // Keep the receiver separate from the WPF window's show/hide cycle.
            CreateHandle(new Forms.CreateParams{Caption="ShotPanel.Shortcuts", Parent=new IntPtr(-3)});
            mapping=new WinV(toggle); Primary=mapping.Active;
            Reserve=RegisterHotKey(Handle,102,0x4006,0x77);
        }
        protected override void WndProc(ref Forms.Message m) {
            if(m.Msg==0x312 && m.WParam.ToInt32()==102) {
                show(); return;
            }
            base.WndProc(ref m);
        }
        public void Dispose() {
            mapping.Dispose();
            if(Reserve)UnregisterHotKey(Handle,102);
            DestroyHandle();
        }
    }
    void TogglePanel() {
        if(exiting || moving!=null || transferring || dragging || !Win.IsEnabled)return;
        if(Exposed())Hide();
        else Open();
    }
    public async void Open() {
        if(exiting)return;
        bool load=!Win.IsVisible || (selected.Items.Count==0 && !busy && preview==null);
        var foreground=GetForegroundWindow();
        if(Win.WindowState==WindowState.Minimized)Win.WindowState=WindowState.Normal;
        Win.Topmost=true;
        Place();
        Win.Show();
        BringToDesktop(foreground);
        Place();
        Win.Activate();
        SetForegroundWindow(handle);
        if(load)await Refresh();
    }
    void Hide(){
        Win.Hide();version++;filter=0;Zoom(null);
        shots.Clear();selected.Items.Clear();busy=false;
        Draw();Busy(false);
    }
    public void Exit(){
        exiting=true;
        keys.Dispose();
        tray.Visible=false;tray.Dispose();
        Application.Current.Shutdown();
    }
    [STAThread] public static void Main(string[] args) {
        using(var gate=new Mutex(false,@"Local\ShotPanel.Screens.7F37C4"))
        using(var signal=new EventWaitHandle(false,EventResetMode.AutoReset,@"Local\ShotPanel.Show.7F37C4")){
            bool owner;
            try{owner=gate.WaitOne(0);}catch(AbandonedMutexException){owner=true;}
            if(!owner){
                using(var self=System.Diagnostics.Process.GetCurrentProcess())
                foreach(var other in System.Diagnostics.Process.GetProcessesByName(self.ProcessName))
                    if(other.Id!=self.Id && other.SessionId==self.SessionId)AllowSetForegroundWindow(other.Id);
                signal.Set();return;
            }
            try{
                var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
                var panel=new Panel();
                panel.Init();
                var wait=ThreadPool.RegisterWaitForSingleObject(signal,(state,timedOut)=>app.Dispatcher.BeginInvoke(new Action(panel.Open)),null,-1,false);
                if(Array.IndexOf(args,"--tray")<0)app.Startup+=(s,e)=>panel.Open();
                app.Run();wait.Unregister(null);
            }finally{gate.ReleaseMutex();}
        }
    }
}
