using System;
using System.IO;
using System.Collections.Generic;
using System.Threading.Tasks;
using System.Windows.Media.Imaging;
using System.Windows.Media;
using Windows.ApplicationModel.DataTransfer;

sealed class Shot {
    public BitmapSource Thumbnail;
    public string Caption, Key, Text;
    public bool IsText { get {return Text!=null;} }
    public static Shot FromText(string text,string key,DateTime time) {
        return new Shot{Text=text,Key=key,Time=time,Caption=time.ToString(time.Date==DateTime.Today?"HH:mm":"dd.MM  HH:mm")};
    }
    public DateTime Time;
    public int Width, Height;
    byte[] original;
    public BitmapSource Decode(int max = 0) {
        using (var buffer = new MemoryStream(original, false)) {
            var bmp = new BitmapImage();
            bmp.BeginInit();
            bmp.CacheOption = BitmapCacheOption.OnLoad;
            bmp.StreamSource = buffer;
            if (max > 0) bmp.DecodePixelWidth = max;
            bmp.EndInit();
            bmp.Freeze();
            return bmp;
        }
    }
    public static Shot Create(byte[] data, string key, DateTime time, string label = null) {
        var item = new Shot { original = data, Key = key, Time = time };
        using (var ms = new MemoryStream(data, false)) {
            var f = BitmapDecoder.Create(ms,BitmapCreateOptions.DelayCreation,BitmapCacheOption.None).Frames[0];
            item.Width = f.PixelWidth; item.Height = f.PixelHeight;
            if ((long)item.Width * item.Height > 90000000) throw new InvalidDataException();
        }
        item.Thumbnail = item.Decode(Math.Max(1,(int)(item.Width * Math.Min(1.0, Math.Min(512.0/item.Width,320.0/item.Height)))));
        item.Caption = label ?? time.ToString(time.Date == DateTime.Today ? "HH:mm" : "dd.MM  HH:mm");
        return item;
    }
    public string Dimensions {get {return Width+" × "+Height;}}
    public static async Task<byte[]> ReadBitmap(DataPackageView view) {
        var reference = await view.GetBitmapAsync();
        using (var random = await reference.OpenReadAsync())
        using (var output = new MemoryStream()) {
            if (random.Size > 134217728UL) throw new InvalidDataException();
            using (var source = random.AsStreamForRead()) await source.CopyToAsync(output);
            return output.ToArray();
        }
    }
    public static async Task<List<Shot>> History(Action<string> warn) {
        var result = new List<Shot>();
        int errors = 0;
        var history = await Clipboard.GetHistoryItemsAsync();
        if (history.Status == ClipboardHistoryItemsResultStatus.Success) {
            foreach (var item in history.Items) {
                try {
                    var view = item.Content;
                    if(view.Contains(StandardDataFormats.Text)){
                        var text=await view.GetTextAsync();
                        if(!string.IsNullOrEmpty(text))result.Add(FromText(text,"txt:"+item.Id,item.Timestamp.LocalDateTime));
                    }
                    if (!view.Contains(StandardDataFormats.Bitmap)) continue;
                    var bytes = await ReadBitmap(view);
                    var time = item.Timestamp.LocalDateTime;
                    var id = item.Id;
                    result.Add(await Task.Run(()=> Create(bytes, id, time)));
                } catch {errors++;}
            }
        } else warn("История недоступна. Проверьте Win + V или добавьте файлы из папки.");
        // Large captures are sometimes present only in the current clipboard.
        try {
            var view = Clipboard.GetContent();
            if (view != null && view.Contains(StandardDataFormats.Bitmap)) {
                var bytes = await ReadBitmap(view);
                if (!result.Exists(i=>!i.IsText && Same(i.original,bytes)))
                    result.Insert(0, await Task.Run(()=>Create(bytes, "now", DateTime.Now,"Сейчас")));
            }
        } catch {if(result.Count==0) errors++;}
        if(errors>0) warn("Не удалось открыть записей: "+errors+". Попробуйте обновить список.");
        return result;
    }
    static bool Same(byte[] a, byte[] b) {
        if (a.Length != b.Length) return false;
        for(int i=0;i<a.Length;i++) if (a[i]!=b[i]) return false;
        return true;
    }
    public void Save(string path) {
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(Decode()));
        using(var f = new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None)) encoder.Save(f);
    }
}
sealed class Selection {
    public readonly List<Shot> Items = new List<Shot>();
    public void Toggle(Shot s) { if(!s.IsText && !Items.Remove(s)) Items.Add(s); }
    public void SelectAll(IEnumerable<Shot> displayed) {
        foreach(var s in displayed) if(!s.IsText && !Items.Contains(s)) Items.Add(s);
    }
    public void Move(Shot from,Shot to) {
        int position = Items.IndexOf(to);
        if (position>=0 && Items.Remove(from)) Items.Insert(position,from);
    }
}
