using System;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using System.Runtime.InteropServices;
using Forms=System.Windows.Forms;

partial class Panel {
    [StructLayout(LayoutKind.Sequential)] struct Box { public int L,T,R,B; }
    [StructLayout(LayoutKind.Sequential)] struct Pixel { public int X,Y; }
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h,out Box r);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr h,int field);
    [DllImport("user32.dll")] static extern int SetWindowLong(IntPtr h,int field,int value);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int ht,uint flags);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Pixel point);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h,int flags);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h,int attr,out int value,int size);
    [ComImport,Guid("A5CD92FF-29BE-454C-8D04-D82879FB3F1B"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IDesktops {
        [return:MarshalAs(UnmanagedType.Bool)] bool IsWindowOnCurrentVirtualDesktop(IntPtr h);
        Guid GetWindowDesktopId(IntPtr h);
        void MoveWindowToDesktop(IntPtr h,ref Guid desktop);
    }
    const int ExStyle=-20, TopFlag=8, ToolFlag=0x80;
    readonly string locationFile=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"ShotPanel","location.txt");
    string screenName;
    int offsetX, offsetY;
    bool dragging;
    void InitOverlay(){
        SetWindowLong(handle,ExStyle,GetWindowLong(handle,ExStyle)|ToolFlag);
        int rounded=2;
        DwmSetWindowAttribute(handle,33,ref rounded,4);
        try{
            var fields=File.ReadAllLines(locationFile);
            if(fields.Length==3 && int.TryParse(fields[1],out offsetX) && int.TryParse(fields[2],out offsetY))screenName=fields[0];
        }catch(IOException){}catch(UnauthorizedAccessException){}
        Get<FrameworkElement>("TitleBar").MouseLeftButtonDown+=(s,e)=>{
            if(e.LeftButton!=MouseButtonState.Pressed || dragging)return;
            dragging=true;
            try {
                Win.DragMove();
                Box r;
                if(!GetWindowRect(handle,out r))return;
                var screen=Forms.Screen.FromHandle(handle);
                screenName=screen.DeviceName;
                offsetX=r.L-screen.WorkingArea.Left;
                offsetY=r.T-screen.WorkingArea.Top;
                Place();
                Directory.CreateDirectory(Path.GetDirectoryName(locationFile));
                File.WriteAllLines(locationFile,new[]{screenName,offsetX.ToString(),offsetY.ToString()});
            }catch(InvalidOperationException){}catch(IOException){}catch(UnauthorizedAccessException){}
            finally{dragging=false;}
        };
        B("Dismiss").Click+=(s,e)=>{if(!transferring)Hide();};
        Win.Deactivated+=(s,e)=>Win.Dispatcher.BeginInvoke(new Action(()=>{
            if(!exiting && Win.IsVisible && !dragging && (GetWindowLong(handle,ExStyle)&TopFlag)==0)Place();
        }));
        HwndSource.FromHwnd(handle).AddHook(OnDisplayChange);
    }
    IntPtr OnDisplayChange(IntPtr h,int msg,IntPtr wp,IntPtr lp,ref bool handled){
        if(msg==0x7e || msg==0x2e0 || (msg==0x1a && wp.ToInt64()==47)){
            Win.Dispatcher.BeginInvoke(new Action(()=>{if(!exiting && Win.IsVisible && !dragging)Place();}));
        }
        return IntPtr.Zero;
    }
    void Place(){
        var saved=Forms.Screen.AllScreens.FirstOrDefault(display=>display.DeviceName==screenName);
        var area=(saved??Forms.Screen.PrimaryScreen).WorkingArea;
        var scale=HwndSource.FromHwnd(handle).CompositionTarget.TransformToDevice;
        Win.Width=Math.Min(456,Math.Max(1,area.Width/scale.M11-12));
        Win.Height=Math.Min(540,Math.Max(1,area.Height/scale.M22-16));
        int dx=Math.Max(0,area.Width-(int)Math.Ceiling(Win.Width*scale.M11));
        int dy=Math.Max(0,area.Height-(int)Math.Ceiling(Win.Height*scale.M22));
        int x=area.Left+Math.Max(0,Math.Min(dx,saved==null?dx-(int)(16*scale.M11):offsetX));
        int y=area.Top+Math.Max(0,Math.Min(dy,saved==null?dy-(int)(16*scale.M22):offsetY));
        // No activation while adjusting the position. The caller chooses focus.
        SetWindowPos(handle,new IntPtr(-1),x,y,0,0,0x0011);
    }
    bool Exposed(){
        if(!Win.IsVisible || Win.WindowState==WindowState.Minimized || (GetWindowLong(handle,ExStyle)&TopFlag)==0)return false;
        int cloaked;
        if(DwmGetWindowAttribute(handle,14,out cloaked,4)==0 && cloaked!=0)return false;
        Box r;
        if(!GetWindowRect(handle,out r))return false;
        int x=(r.L+r.R)/2;
        return GetAncestor(WindowFromPoint(new Pixel{X=x,Y=r.T+18}),2)==handle ||
               GetAncestor(WindowFromPoint(new Pixel{X=x,Y=(r.T+r.B)/2}),2)==handle;
    }
    void BringToDesktop(IntPtr foreground){
        int cloaked;
        if(foreground==IntPtr.Zero || foreground==handle || DwmGetWindowAttribute(handle,14,out cloaked,4)!=0 || cloaked==0)return;
        try {
            var desks=(IDesktops)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("AA509086-5CA9-4C25-8F95-589D3C07B48A")));
            try{
                if(!desks.IsWindowOnCurrentVirtualDesktop(handle)){
                    var desktop=desks.GetWindowDesktopId(foreground);
                    if(desktop!=Guid.Empty)desks.MoveWindowToDesktop(handle,ref desktop);
                }
            }finally{Marshal.ReleaseComObject(desks);}
        }catch(COMException){}
    }
}
