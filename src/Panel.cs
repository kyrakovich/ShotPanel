using System;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Reflection;
using System.Windows.Markup;
using Microsoft.Win32;

partial class Panel {
    public Window Win;
    T Get<T>(string name) where T:class {return (T)Win.FindName(name);}
    Button B(string name){return Get<Button>(name);}
    TextBlock T(string name){return Get<TextBlock>(name);}
    readonly List<Shot> shots = new List<Shot>();
    readonly Selection selected = new Selection();
    readonly Dictionary<Shot,Action<int>> markers = new Dictionary<Shot,Action<int>>();
    WrapPanel tiles;
    StackPanel queue;
    ScrollViewer gallery, strip;
    Shot preview, moving;
    bool busy, oldest;
    int version, filter;
    const string help = "Клик по тексту копирует его. Снимки отмечайте по порядку.";
    static readonly Brush accent = ColorBrush("#80D7FF"), ink = ColorBrush("#10202D"),
        tileBrush = ColorBrush("#252931"), shadow = ColorBrush("#C017181B"), dim = ColorBrush("#BBC2CE");
    static Brush ColorBrush(string value){
        var b=(Brush)new BrushConverter().ConvertFromString(value); b.Freeze(); return b;
    }
    public Panel() {
        using (var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream("Panel.xaml"))
            Win=(Window)XamlReader.Load(stream);
        Win.Height=Math.Min(Win.Height,SystemParameters.WorkArea.Height-32);
        Win.Width=Math.Min(Win.Width,SystemParameters.WorkArea.Width-32);
        tiles=Get<WrapPanel>("Tiles");
        queue=Get<StackPanel>("Queue");
        gallery=Get<ScrollViewer>("Gallery");
        strip=Get<ScrollViewer>("Strip");
        gallery.ScrollChanged+=(s,e)=>{if(e.ViewportWidthChange!=0) Resize();};
        gallery.SizeChanged+=(s,e)=>Resize();
        strip.PreviewMouseWheel+=(s,e)=>{strip.ScrollToHorizontalOffset(strip.HorizontalOffset-e.Delta);e.Handled=true;};
        B("Mixed").Click+=(s,e)=>Filter(0);
        B("Pictures").Click+=(s,e)=>Filter(1);
        B("Texts").Click+=(s,e)=>Filter(2);
        B("Refresh").Click+=async (s,e)=>await Refresh();
        B("Import").Click+=async (s,e)=>await Import();
        B("Sort").Click+=(s,e)=>{
            oldest=!oldest;
            B("Sort").Content=oldest ? "↑ Старые":"↓ Новые";
            B("Sort").ToolTip=(oldest?"Сначала старые":"Сначала новые")+". Нажмите, чтобы изменить порядок.";
            Draw();gallery.ScrollToTop();
        };
        B("All").Click+=(s,e)=>SelectAll();
        B("Clear").Click+=(s,e)=>{selected.Items.Clear();Number();};
        B("Copy").Click+=async (s,e)=>await Transfer(false);
        Point? start=null;
        B("Drag").PreviewMouseLeftButtonDown+=(s,e)=>start=e.GetPosition(Win);
        B("Drag").PreviewMouseLeftButtonUp+=(s,e)=>{start=null;T("Status").Text="Зажмите кнопку «Перетащить» и тяните файлы в чат.";};
        B("Drag").PreviewMouseMove+=async (s,e)=>{
            if(start.HasValue && e.LeftButton==MouseButtonState.Pressed && (e.GetPosition(Win)-start.Value).Length>4) {
                start=null; Mouse.Capture(null); await Transfer(true);
            }
        };
        B("Back").Click+=(s,e)=>Zoom(null);
        B("Toggle").Click+=(s,e)=>{if(preview!=null){var current=preview; Zoom(null); if(current.IsText)CopyText(current);else Toggle(current);}};
        Get<Image>("Large").MouseLeftButtonDown+=(s,e)=>ImageSize(Get<ScrollViewer>("ZoomView").HorizontalScrollBarVisibility==ScrollBarVisibility.Disabled);
        Win.PreviewKeyDown+=async (s,e)=>{ if(moving!=null)return;
            if(e.Key==Key.Escape){e.Handled=true;if(preview!=null)Zoom(null);else if(!busy) Hide();return;}
            if(busy||preview!=null)return;
            if(Keyboard.Modifiers==ModifierKeys.Control){
                if(e.Key==Key.A){e.Handled=true;SelectAll();}
                if(e.Key==Key.C){e.Handled=true;await Transfer(false);}
            }
            if(e.Key==Key.F5){e.Handled=true;await Refresh();}
        };
        Draw();
    }
    void Resize(){
        double w=gallery.ViewportWidth;
        if(w<1)return;
        tiles.ItemWidth=Math.Floor((w-4)/Math.Max(2,Math.Floor(w/223)));
    }
    void Busy(bool value){
        busy=value;
        foreach(var key in new[]{"Refresh","Import","All","Clear","Copy","Drag","Sort","Mixed","Pictures","Texts","Native"}) B(key).IsEnabled=!value;
        tiles.IsEnabled=queue.IsEnabled=!value;
        if(!value)Number();
    }
    public async Task Refresh() {
        if(busy || preview!=null)return;
        int n=++version;
        Busy(true); T("Status").Text="Загружаю миниатюры…";
        if(shots.Count==0)T("Empty").Text="Загрузка истории…";
        string notice=null;
        try{
            var data=await Shot.History(msg=>notice=msg);
            if(n!=version)return;
            data.AddRange(shots.Where(i=>i.Key.StartsWith("file:")));
            var keep=new List<Shot>();
            foreach(var old in selected.Items) {
                var same=data.FirstOrDefault(i=>i.Key==old.Key && i.Key!="now");
                if(same!=null)keep.Add(same);
            }
            selected.Items.Clear();selected.Items.AddRange(keep);
            shots.Clear();shots.AddRange(data);Draw();gallery.ScrollToTop();
        }catch {if(n==version)Draw();notice="Не удалось прочитать буфер. Обновите список или добавьте файлы.";}
        finally { if(n==version){Busy(false);if(notice!=null)T("Status").Text=notice;} }
    }
    async Task Import() {
        if(busy)return;
        var dialog=new OpenFileDialog{Multiselect=true,Title="Добавить снимки",Filter="Изображения|*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff"};
        if(dialog.ShowDialog(Win)!=true)return;
        int n=version;Busy(true);
        int failed=0;
        foreach(var path in dialog.FileNames){
            if(n!=version)return;
            try{
                if(shots.Any(i=>i.Key=="file:"+path))continue;
                var item=await Task.Run(()=>{
                    if(new FileInfo(path).Length>134217728L) throw new IOException();
                    return Shot.Create(File.ReadAllBytes(path),"file:"+path,File.GetLastWriteTime(path),Path.GetFileName(path));
                });
                if(n!=version)return;
                shots.Insert(0,item);
            }catch{failed++;}
        }
        if(n!=version)return;
        if(filter==2)filter=0;Draw();Busy(false);gallery.ScrollToTop();
        if(failed>0)T("Status").Text="Не удалось загрузить файлов: "+failed;
    }
    void Filter(int n){
        filter=n;Draw();gallery.ScrollToTop();
    }
    IEnumerable<Shot> Displayed(){
        var subset=shots.Where(i=>filter==0 || (filter==2)==i.IsText);
        return oldest?subset.OrderBy(i=>i.Time):subset.OrderByDescending(i=>i.Time);
    }
    void SelectAll(){if(filter!=2){selected.SelectAll(Displayed());Number();}}
    static DataObject PlainText(string text){
        var data=new DataObject();data.SetText(text,TextDataFormat.UnicodeText);return data;
    }
    void CopyText(Shot item) {
        if(busy)return;
        try{
            Clipboard.SetDataObject(PlainText(item.Text),true);
            if(selected.Items.Count==0)Hide();
            else T("Status").Text="Текст скопирован. Выбор снимков сохранён.";
        }catch{T("Status").Text="Буфер занят. Попробуйте ещё раз.";}
    }
    void Toggle(Shot item){
        selected.Toggle(item);Number();
        if(selected.Items.Contains(item))strip.ScrollToRightEnd();
    }
    void ImageSize(bool expand){
        var view=Get<ScrollViewer>("ZoomView");
        var image=Get<Image>("Large");
        view.HorizontalScrollBarVisibility=view.VerticalScrollBarVisibility=expand?ScrollBarVisibility.Auto:ScrollBarVisibility.Disabled;
        image.Stretch=expand?Stretch.None:Stretch.Uniform;
        view.ScrollToHome();
    }
    void Zoom(Shot item){
        try {
            bool isText=item!=null && item.IsText;
            Get<Image>("Large").Source=item==null || isText ? null:item.Decode();
            ImageSize(false);
            Get<ScrollViewer>("ZoomView").Visibility=isText?Visibility.Collapsed:Visibility.Visible;
            var text=Get<TextBox>("LongText");
            text.Visibility=isText?Visibility.Visible:Visibility.Collapsed;
            text.Text=isText?item.Text:"";text.ScrollToHome();
            preview=item;
            Get<Grid>("Overlay").Visibility=item==null ? Visibility.Collapsed:Visibility.Visible;
            if(item!=null){
                T("Details").Text=isText?"Фрагмент — Ctrl + C":item.Dimensions;
                B("Toggle").Content=isText?"Скопировать текст":selected.Items.Contains(item)?"Убрать из выбора":"Выбрать";
                B("Toggle").Focus();
            }else Win.Focus();
        }catch{T("Status").Text="Не удалось открыть оригинал.";}
    }
    void Draw(){
        markers.Clear();tiles.Children.Clear();
        int txt=shots.Count(i=>i.IsText);
        var tabs=new[]{"Mixed","Pictures","Texts"};
        var labels=new[]{"Все  "+shots.Count,"Снимки  "+(shots.Count-txt),"Текст  "+txt};
        for(int i=0;i<tabs.Length;i++){
            var tab=B(tabs[i]);tab.Content=labels[i];
            tab.Foreground=filter==i?ink:dim;
            tab.Background=filter==i?accent:tileBrush;
        }
        B("All").Visibility=filter==2?Visibility.Collapsed:Visibility.Visible;
        T("Empty").Text=Displayed().Any()?"":filter==2?"Скопируйте текст с помощью Ctrl + C и нажмите F5.":"В буфере пока нет записей этого типа. Нажмите F5, чтобы обновить.";
        T("Empty").IsHitTestVisible=false;
        foreach(var item in Displayed())tiles.Children.Add(item.IsText?TextCard(item):Card(item,false));
        Resize();Number();
    }
    Button TextCard(Shot item){
        var card=new Button{Background=tileBrush,Padding=new Thickness(0),Height=122,Margin=new Thickness(3),
            BorderThickness=new Thickness(2),ToolTip="Скопировать текст  ·  Правая кнопка — читать полностью"};
        var pane=new DockPanel{Height=118};
        pane.SetBinding(FrameworkElement.WidthProperty,new System.Windows.Data.Binding("ActualWidth"){Source=card,Converter=new Inset()});
        var info=new DockPanel{Margin=new Thickness(8,3,8,4)};
        var right=new TextBlock{Text="Копировать",Foreground=accent,FontSize=12};
        DockPanel.SetDock(right,Dock.Right);info.Children.Add(right);
        info.Children.Add(new TextBlock{Text=item.Caption,Foreground=dim,FontSize=12});
        DockPanel.SetDock(info,Dock.Bottom);pane.Children.Add(info);
        var sample=item.Text.Length>450?item.Text.Substring(0,450)+"…":item.Text;
        pane.Children.Add(new TextBlock{Text=sample,TextWrapping=TextWrapping.Wrap,TextTrimming=TextTrimming.CharacterEllipsis,
            FontSize=13,Margin=new Thickness(9,7,9,1),Foreground=Brushes.WhiteSmoke});
        card.Content=pane;
        card.Click+=(s,e)=>CopyText(item);
        card.MouseRightButtonUp+=(s,e)=>{e.Handled=true;Zoom(item);};
        return card;
    }
    Button Card(Shot item,bool small) {
        var grid=new Grid();
        var img=new Image{Source=item.Thumbnail,Stretch=Stretch.Uniform,Margin=new Thickness(2)};
        RenderOptions.SetBitmapScalingMode(img,BitmapScalingMode.HighQuality);
        grid.Children.Add(img);
        int d=small?19:23;
        var digit=new TextBlock{VerticalAlignment=VerticalAlignment.Center,HorizontalAlignment=HorizontalAlignment.Center,
            FontWeight=FontWeights.Bold,FontSize=small?11:12,Foreground=ink};
        var circle=new Border{Child=digit,Width=d,Height=d,Margin=new Thickness(small?1:4),CornerRadius=new CornerRadius(14),
            BorderBrush=Brushes.White,BorderThickness=new Thickness(1.5),Background=shadow,
            VerticalAlignment=VerticalAlignment.Top,HorizontalAlignment=small?HorizontalAlignment.Left:HorizontalAlignment.Right};
        grid.Children.Add(circle);
        if(!small){
            var info=new DockPanel{Margin=new Thickness(6,2,6,4)};
            var size=new TextBlock{Text=item.Dimensions,Foreground=dim,FontSize=12};
            DockPanel.SetDock(size,Dock.Right);info.Children.Add(size);
            info.Children.Add(new TextBlock{Text=item.Caption,TextTrimming=TextTrimming.CharacterEllipsis,Margin=new Thickness(0,0,6,0),FontSize=12});
            grid.RowDefinitions.Add(new RowDefinition());
            grid.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
            Grid.SetRow(info,1);grid.Children.Add(info);
        }
        var card=new Button{Content=grid,Background=tileBrush,Padding=new Thickness(0),Height=small?44:122,
            BorderThickness=new Thickness(2),Margin=small?new Thickness(0,0,5,0):new Thickness(3),
            ToolTip=small?"Перетащите для изменения порядка. Щелчок убирает снимок.":"Выбрать  ·  Правая кнопка — увеличить"};
        if(small)card.Width=65;
        grid.SetBinding(FrameworkElement.WidthProperty,new System.Windows.Data.Binding("ActualWidth"){Source=card,Converter=new Inset()});
        grid.Height=card.Height-4;
        Action<int> mark=index=>{
            circle.Background=index>0?accent:shadow;
            circle.BorderBrush=index>0?accent:Brushes.White;
            digit.Text=index>0?index.ToString():"";
            card.BorderBrush=index>0&&!small?accent:Brushes.Transparent;
            System.Windows.Automation.AutomationProperties.SetName(card,item.Caption+" "+item.Dimensions+(index>0?" № "+index:""));
        };
        if(!small)markers[item]=mark;
        else {
            mark(selected.Items.IndexOf(item)+1);
            card.AllowDrop=true;
            Point? down=null;
            card.PreviewMouseLeftButtonDown+=(s,e)=>down=e.GetPosition(Win);
            card.PreviewMouseLeftButtonUp+=(s,e)=>down=null;
            card.PreviewMouseMove+=(s,e)=>{
                if(down.HasValue && e.LeftButton==MouseButtonState.Pressed && (e.GetPosition(Win)-down.Value).Length>5) {
                    down=null;Mouse.Capture(null);
                    moving=item; try { DragDrop.DoDragDrop(card,new DataObject("ShotPanel.Internal","Move"),DragDropEffects.Move); } finally { moving=null; }
                }
            };
            card.DragOver+=(s,e)=>{
                e.Effects=moving!=null && e.Data.GetDataPresent("ShotPanel.Internal")?DragDropEffects.Move:DragDropEffects.None;
                if(e.Effects==DragDropEffects.Move){
                    var x=e.GetPosition(strip).X;
                    if(x<28)strip.LineLeft();if(x>strip.ActualWidth-28)strip.LineRight();
                    card.BorderBrush=accent;
                }
                e.Handled=true;
            };
            card.DragLeave+=(s,e)=>card.BorderBrush=Brushes.Transparent;
            card.Drop+=(s,e)=>{
                if(!e.Data.GetDataPresent("ShotPanel.Internal")) return;
                if(moving==null)return;
                if(selected.Items.Contains(moving)) {
                    selected.Move(moving,item);Number();
                }
                e.Handled=true;
            };
        }
        card.Click+=(s,e)=>Toggle(item);
        card.MouseRightButtonUp+=(s,e)=>{e.Handled=true;Zoom(item);};
        return card;
    }
    sealed class Inset:System.Windows.Data.IValueConverter {
        public object Convert(object v,Type t,object p,System.Globalization.CultureInfo c){return Math.Max(0,(double)v-4);}
        public object ConvertBack(object v,Type t,object p,System.Globalization.CultureInfo c){throw new NotSupportedException();}
    }
    void Number(){
        foreach(var kv in markers)kv.Value(selected.Items.IndexOf(kv.Key)+1);
        int n=selected.Items.Count;
        queue.Children.Clear();
        foreach(var item in selected.Items)queue.Children.Add(Card(item,true));
        Get<StackPanel>("Actions").Visibility=n==0?Visibility.Collapsed:Visibility.Visible;
        T("Chosen").Text=n==0?"Порядок выбора":"Выбрано: "+n;
        B("Copy").Content=n==0?"Копировать":"Копировать  ·  "+n;
        B("Clear").IsEnabled=B("Copy").IsEnabled=B("Drag").IsEnabled=!busy && n>0;
        B("All").IsEnabled=!busy && filter!=2 && n<shots.Count(s=>!s.IsText);
        T("Status").Text=n>0?"Меняйте порядок мышью. После копирования вставьте через Ctrl + V.":filter==2?"Клик копирует текст. Правый клик открывает его целиком.":filter==1?"Выбирайте снимки по порядку. Правый клик увеличит снимок.":help;
    }
}
