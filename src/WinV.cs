using System;
using System.Runtime.InteropServices;
using System.Threading;
using Forms=System.Windows.Forms;

// A dedicated message loop keeps the Win+V mapping responsive during PNG export.
sealed class WinV : IDisposable {
    delegate IntPtr Proc(int code,IntPtr message,IntPtr data);
    [DllImport("user32.dll")] static extern IntPtr SetWindowsHookEx(int type,Proc callback,IntPtr module,uint thread);
    [DllImport("kernel32.dll")] static extern IntPtr GetModuleHandle(string name);
    [DllImport("user32.dll")] static extern bool UnhookWindowsHookEx(IntPtr hook);
    [DllImport("user32.dll")] static extern IntPtr CallNextHookEx(IntPtr handle,int code,IntPtr msg,IntPtr data);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk,byte sc,uint flags,UIntPtr tag);
    readonly Proc callback;
    readonly Action open;
    readonly Thread worker;
    readonly Forms.ApplicationContext loop=new Forms.ApplicationContext();
    static readonly UIntPtr tag=new UIntPtr(0x53505631u);
    IntPtr hook;
    bool consumed;
    public bool Active {get {return hook!=IntPtr.Zero;}}
    public WinV(Action show) {
        open=show;callback=Filter;
        using(var ready=new ManualResetEvent(false)){
            worker=new Thread(new ThreadStart(()=>{
                hook=SetWindowsHookEx(13,callback,GetModuleHandle(null),0);
                ready.Set();
                if(!Active)return;
                try{Forms.Application.Run(loop);}
                finally{UnhookWindowsHookEx(hook);hook=IntPtr.Zero;}
            }));
            worker.IsBackground=true;
            worker.SetApartmentState(ApartmentState.STA);
            worker.Start();ready.WaitOne();
        }
    }
    static bool Down(int key){return GetAsyncKeyState(key)<0;}
    IntPtr Filter(int code,IntPtr msg,IntPtr data) {
        // Only V can trigger a change. Do not retain input or modify other shortcuts.
        if(code==0 && Marshal.ReadInt32(data)==0x56 && Marshal.ReadIntPtr(data,16).ToInt64()!=(long)tag.ToUInt32()){
            bool up=(Marshal.ReadInt32(data,8)&0x80)!=0;
            if(consumed){
                if(up)consumed=false;
                return new IntPtr(1);
            }
            if(!up && (Down(0x5B)||Down(0x5C)) && !Down(16) && !Down(17) && !Down(18)){
                consumed=true;
                // Unassigned key prevents the Windows key alone from opening Start.
                keybd_event(0xE8,0,0,tag);keybd_event(0xE8,0,2,tag);
                open();
                return new IntPtr(1);
            }
        }
        return CallNextHookEx(IntPtr.Zero,code,msg,data);
    }
    public static void NativeHistory(){
        if(Down(0x5B)||Down(0x5C)||Down(16)||Down(17)||Down(18)||Down(0x56))return;
        keybd_event(0x5B,0x5B,1,tag);
        keybd_event(0x56,0x2F,0,tag);
        keybd_event(0x56,0x2F,2,tag);
        keybd_event(0x5B,0x5B,3,tag);
    }
    public void Dispose(){
        loop.ExitThread();
        worker.Join(300);
    }
}
