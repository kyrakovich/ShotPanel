using System;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Controls;
using System.Runtime.InteropServices;
using Com=System.Runtime.InteropServices.ComTypes;
using System.Collections.Generic;
using System.Text;
class Test {
 [STAThread] static void Main(){
 var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
 app.Startup+=(sender,args)=>{
 try{
 var p=new Panel();
 p.TestPanel();
 app.Shutdown();
 }catch(Exception e){Console.WriteLine(e);Environment.ExitCode=1;app.Shutdown(1);}
 };
 app.Run();
 }
}
partial class Panel{
 [DllImport("ole32.dll")]static extern void ReleaseStgMedium(ref Com.STGMEDIUM med);
 [DllImport("shell32.dll",CharSet=CharSet.Unicode)]static extern uint DragQueryFile(IntPtr hdrop,uint n,StringBuilder text,uint size);
 static Shot Sample(int n) {
    var v=new DrawingVisual();
    int w=500+10*n, h=266+20*(n%2);
    using(var dc=v.RenderOpen()){
      dc.DrawRectangle(ColorBrush(new[]{"#344461","#396258","#936355","#554472","#3E5570"}[n%5]),null,new Rect(0,0,w,h));
      dc.DrawEllipse(Brushes.Beige,null,new Point(380,68),30,30);
      for (int i=0;i<6;i++)dc.DrawRoundedRectangle(i==0?accent:dim,null,new Rect(27,30+i*35,70+(i*n*41)%220,12),6,6);
    }
    var bitmap=new RenderTargetBitmap(w,h,96,96,PixelFormats.Pbgra32);
    bitmap.Render(v);
    var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));
    using(var ms=new MemoryStream()){encoder.Save(ms);return Shot.Create(ms.ToArray(),"id"+n,DateTime.Today.AddHours(16).AddMinutes(-n*5));}
 }
 public void TestPanel(){
    Action<string> render=name=>{
        Win.UpdateLayout(); System.Windows.Threading.Dispatcher.CurrentDispatcher.Invoke(()=>{},System.Windows.Threading.DispatcherPriority.ApplicationIdle);Win.UpdateLayout(); Console.WriteLine("Gallery: "+gallery.ViewportWidth+" tile width="+tiles.ItemWidth+" panel width="+tiles.ActualWidth);
        var img=new RenderTargetBitmap((int)Win.ActualWidth,(int)Win.ActualHeight,96,96,PixelFormats.Pbgra32);
        img.Render((Grid)Win.Content);
        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(img));
        using(var f=File.Create("build/"+name+".png"))encoder.Save(f);
    };
    Win.WindowStartupLocation=WindowStartupLocation.Manual;Win.Left=-20000;Win.Top=-20000;Win.ShowInTaskbar=false;Win.ShowActivated=false;
    Win.Show();
    render("empty");
    for(int i=0;i<16;i++)shots.Add(Sample(i));
    Draw();render("compact");
    foreach(int i in new[]{3,0,4,2}) ((Button)tiles.Children[i]).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    render("selected");
    Zoom(shots[1]);render("zoom");Zoom(null);
    string example="Отправить макеты\r\nГлавная и каталог  📸\r\nВерсия\t2";
    var test=Shot.FromText(example,"txt:sample",DateTime.Today.AddHours(16).AddMinutes(1));
    shots.Add(test);
    Filter(0);render("mixed");
    Filter(2);if(tiles.Children.Count!=1)throw new Exception("Text filter");
    Zoom(test);render("plain");
    if(Get<System.Windows.Controls.TextBox>("LongText").Text!=example || PlainText(example).GetText()!=example)throw new Exception("Unicode");
    Zoom(null);Filter(1);if(tiles.Children.Count!=16)throw new Exception("Shots filter");
    Filter(0);
    Console.WriteLine("Unicode text, filter and preview OK");
    Win.Width=420;Win.Height=448;SelectAll();render("narrow");
    if(selected.Items.Count!=16 || selected.Items.Any(it=>it.IsText))throw new Exception("Mixed selection");
    var paths=Files.Write(selected.Items.Take(4).ToArray(),Path.GetFullPath("build/check"));
    var data=Files.Package(paths);
    var format=new Com.FORMATETC{cfFormat=15,dwAspect=Com.DVASPECT.DVASPECT_CONTENT,lindex=-1,tymed=Com.TYMED.TYMED_HGLOBAL};
    Com.STGMEDIUM medium;
    ((Com.IDataObject)data).GetData(ref format,out medium);
    try{
        if(DragQueryFile(medium.unionmember,0xffffffff,null,0)!=4)throw new Exception("File count");
        for(int i=0;i<4;i++){
            var path=new StringBuilder(1024);
            DragQueryFile(medium.unionmember,(uint)i,path,1024);
            var shot=Shot.Create(File.ReadAllBytes(path.ToString()),"x",DateTime.Now);
            Console.WriteLine(Path.GetFileName(path.ToString())+" "+shot.Dimensions);
            if(shot.Width!=new[]{530,500,540,520}[i]||shot.Dimensions!=selected.Items[i].Dimensions||path.ToString()!=paths[i])throw new Exception("Output mismatch");
        }
    }finally{ReleaseStgMedium(ref medium);}
    Console.WriteLine("Native CF_HDROP order & dimensions: OK");
    string folder=Path.GetDirectoryName(paths[0]);
    string root=Directory.GetParent(folder).FullName;
    Files.Clean(root);
    if(!File.Exists(paths[0]))throw new Exception("Early cleanup");
    var old=DateTime.UtcNow.AddDays(-2);
    foreach(var path in paths)File.SetLastWriteTimeUtc(path,old);
    Directory.SetCreationTimeUtc(folder,old);
    Files.Clean(root);
    if(Directory.Exists(folder))throw new Exception("Stale batch");
    Console.WriteLine("Temporary PNG cleanup: OK");    Hide();
 }
}
