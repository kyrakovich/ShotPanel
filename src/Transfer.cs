using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Input;
using System.Text.RegularExpressions;

static class Files {
    public static readonly string Root=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"ShotPanel","Temp");
    public static string[] Write(Shot[] items,string root) {
        var dir=Path.Combine(root,Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        var paths=new string[items.Length];
        for(int i=0;i<items.Length;i++){
            paths[i]=Path.Combine(dir,(i+1).ToString(items.Length<100?"00":"0000")+".png");
            items[i].Save(paths[i]);
        }
        return paths;
    }
    public static DataObject Package(string[] paths) {
        var data=new DataObject();
        data.SetData(DataFormats.FileDrop,paths);
        data.SetData("Preferred DropEffect",new MemoryStream(new byte[]{1,0,0,0}));
        return data;
    }
    public static void Clean(string root) {
        try{
            if(!Directory.Exists(root))return;
            foreach(string dir in Directory.GetDirectories(root)) {
                if(!Regex.IsMatch(Path.GetFileName(dir),"^[a-f0-9]{32}$"))continue;
                try{
                    if((File.GetAttributes(dir)&FileAttributes.ReparsePoint)!=0 || Directory.GetCreationTimeUtc(dir)>DateTime.UtcNow.AddDays(-1))continue;
                    foreach(string file in Directory.GetFiles(dir)) {
                        if(Regex.IsMatch(Path.GetFileName(file),@"^[0-9]{2,6}\.png$")&&File.GetLastWriteTimeUtc(file)<DateTime.UtcNow.AddDays(-1))File.Delete(file);
                    }
                    Directory.Delete(dir,false);
                }catch{}
            }
        }catch{}
    }
}
partial class Panel {
    bool transferring;
    async Task Transfer(bool drag) {
        if(busy||selected.Items.Count==0)return;
        var batch=selected.Items.ToArray();
        transferring=true;
        Busy(true);T("Status").Text="Подготовка PNG…";
        string notice=null;
        bool success=false;
        try{
            var paths=await Task.Run(()=>Files.Write(batch,Files.Root));
            var data=Files.Package(paths);
            if(drag){
                if(Mouse.LeftButton!=MouseButtonState.Pressed)notice="Удерживайте кнопку мыши до появления значка файлов.";
                else success=DragDrop.DoDragDrop(Win,data,DragDropEffects.Copy)!=DragDropEffects.None;
            }else{
                for(int attempt=0;;attempt++){
                    try{System.Windows.Clipboard.SetDataObject(data,true);success=true;break;}
                    catch(System.Runtime.InteropServices.COMException){if(attempt>=3)throw;} await Task.Delay(100);
                }
            }
        }catch{notice="Не удалось передать файлы. Проверьте свободное место и повторите.";}
        finally{
            transferring=false;
            Busy(false);
            if(success)Hide();
            else if(notice!=null)T("Status").Text=notice;
        }
    }
}
