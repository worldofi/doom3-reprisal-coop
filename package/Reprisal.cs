using System;
using System.IO;
using System.Drawing;
using System.Windows.Forms;
using System.Net;
using System.Net.Sockets;
using System.Diagnostics;
using System.Linq;

class WorldSave {
 public string Name,Addon;public DateTime Time;
 public override string ToString(){return Name+"  ·  "+Time.ToString("yyyy-MM-dd HH:mm");}
}

class Reprisal : Form {
 readonly Color amber=Color.FromArgb(255,154,73);
 readonly Color steel=Color.FromArgb(42,52,61);
 ComboBox ip,video,map,save,category;
 CheckBox window,ff,hellraiser;
 NumericUpDown hp;
 string root=AppDomain.CurrentDomain.BaseDirectory;
 T Add<T>(T c,int x,int y,int w,int h) where T:Control {
   c.SetBounds(x,y,w,h); Controls.Add(c);return c;
 }
 void LabelAt(string text,int x,int y,int width){
   Add(new Label{Text=text,ForeColor=Color.LightSteelBlue},x,y,width,25);
 }
 ComboBox ListAt(int x,int y,int w,params string[] items){
   var c=Add(new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,FlatStyle=FlatStyle.Flat,BackColor=steel,ForeColor=Color.White},x,y,w,32);
   c.Items.AddRange(items);if(items.Length>0)c.SelectedIndex=0;return c;
 }
 Button ActionAt(string title,int x,Color bg){
   var b=Add(new Button{Text=title,FlatStyle=FlatStyle.Flat,BackColor=bg,ForeColor=bg==amber?Color.Black:Color.White,Cursor=Cursors.Hand},x,318,211,49);
   b.FlatAppearance.BorderSize=0;return b;
 }
 Reprisal(){
   Text="Doom 3 Reprisal COOP";Font=new Font("Segoe UI",10);BackColor=Color.FromArgb(20,27,34);ForeColor=Color.White;
   AutoScaleMode=AutoScaleMode.Dpi;FormBorderStyle=FormBorderStyle.FixedSingle;MaximizeBox=false;
   StartPosition=FormStartPosition.CenterScreen;ClientSize=new Size(500,415);
   Add(new Label{Text="REPRISAL  /  COOP",Font=new Font("Segoe UI",19,FontStyle.Bold),ForeColor=amber},30,18,350,43);
   LabelAt("0.6.1-dev",403,30,75);
   LabelAt("Host IPv4    ·    your own to host, the host's to join",32,76,455);
   ip=ListAt(32,101,436);ip.DropDownStyle=ComboBoxStyle.DropDown;
   foreach(var a in System.Net.NetworkInformation.NetworkInterface.GetAllNetworkInterfaces().Where(n=>n.OperationalStatus==System.Net.NetworkInformation.OperationalStatus.Up).OrderByDescending(n=>n.GetIPProperties().GatewayAddresses.Any(g=>g.Address.AddressFamily==AddressFamily.InterNetwork)).SelectMany(n=>n.GetIPProperties().UnicastAddresses).Select(u=>u.Address).Where(Private))ip.Items.Add(a.ToString());
   if(!ip.Items.Contains("127.0.0.1"))ip.Items.Add("127.0.0.1");
   ip.SelectedIndex=0;
   LabelAt("Resolution",32,143,200);LabelAt("Starting map (host)",257,143,220);
   video=ListAt(32,168,211,"1920 × 1080","1600 × 900","1280 × 720","3840 × 2160");
   category=ListAt(257,168,211,"All maps","Campaign","Special and test","Multiplayer");
   map=ListAt(257,198,211);
   map.DropDownWidth=385;
   try {
     var maps=MapCatalog.Scan(Path.Combine(root,@".local\game"));
     EventHandler refresh=(sender,e)=>{
       map.Items.Clear();
       map.Items.AddRange(maps.Where(item=>category.SelectedIndex==0||item.Category==(string)category.SelectedItem).Cast<object>().ToArray());
       if(map.Items.Count>0)map.SelectedIndex=0;
     };
     category.SelectedIndexChanged+=refresh;
     refresh(null,EventArgs.Empty);
     if(maps.Count==0)Shown+=(s,e)=>MessageBox.Show("Game data is missing, so the map list is empty. Run Setup.cmd, then open the launcher again.");
   } catch (IOException e) {
     MessageBox.Show("Could not read the map list. "+e.Message);
   } catch (InvalidDataException e) {
     MessageBox.Show("A game data package is damaged. "+e.Message);
   }
   window=Add(new CheckBox{Text="Windowed"},32,208,104,29);
   hellraiser=Add(new CheckBox{Text="Hellraiser"},140,208,105,29);
   hellraiser.CheckedChanged+=(s,e)=>{
     if(!hellraiser.Checked||File.Exists(Path.Combine(root,@".local\game\Doom3Reprisal\addons\zz_coop_hellraiser.pk4")))return;
     hellraiser.Checked=false;
     if(MessageBox.Show("Hellraiser is not installed in this folder. Install it now? You will need the hellraiser_addon_v1.rar archive. Tick the box again when it is done.","Hellraiser",MessageBoxButtons.YesNo)==DialogResult.Yes)
       try{Process.Start(new ProcessStartInfo(Path.Combine(root,"Hellraiser.cmd")){WorkingDirectory=root,UseShellExecute=true});}catch(Exception x){MessageBox.Show(x.Message);}
   };
   ff=Add(new CheckBox{Text="Friendly fire"},257,231,215,29);
   LabelAt("Min. HP after death",257,269,155);
   hp=Add(new NumericUpDown{Minimum=1,Maximum=200,Value=100},410,266,58,27);
   LabelAt("Host progress",32,242,200);
   save=ListAt(32,266,211,"New game","Continue last game","Load slot 1","Load slot 2");
   string worlds=Path.Combine(root,@".local\profiles\host\Doom3Reprisal\coop\saves");
   if(Directory.Exists(worlds))
     foreach(var file in new DirectoryInfo(worlds).GetFiles("*.save").Where(f=>f.Extension==".save"&&System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileNameWithoutExtension(f.Name),"^[a-zA-Z0-9_]{1,64}$")).OrderByDescending(f=>f.LastWriteTimeUtc))
       save.Items.Add(new WorldSave{Name=Path.GetFileNameWithoutExtension(file.Name),Time=file.LastWriteTime,Addon=AddonOf(Path.ChangeExtension(file.FullName,".txt"))});
   save.DropDownWidth=330;
   save.SelectedIndexChanged+=(s,e)=>{ category.Enabled=map.Enabled=save.SelectedIndex==0;
     var chosen=save.SelectedItem as WorldSave;
     if(chosen!=null&&chosen.Addon!=null)hellraiser.Checked=chosen.Addon!="";
   };
   ActionAt("HOST GAME",32,amber).Click+=(s,e)=>Run(true);
   ActionAt("JOIN GAME",257,steel).Click+=(s,e)=>Run(false);
   LabelAt("Trusted LAN or private VPN only",32,380,445);
 }
 // Fourth quoted field of the save description; null in saves made before it existed.
 static string AddonOf(string file){
   try{
     var m=System.Text.RegularExpressions.Regex.Matches(File.ReadAllText(file),"\"([^\"]*)\"");
     return m.Count>3?m[3].Groups[1].Value:null;
   }catch(IOException){return null;}
 }
 static bool Private(IPAddress a){
   if(a.AddressFamily!=AddressFamily.InterNetwork)return false;
   var b=a.GetAddressBytes();
   return b[0]==10||b[0]==192&&b[1]==168||b[0]==172&&b[1]>=16&&b[1]<=31||b[0]==100&&b[1]>=64&&b[1]<=127;
 }
 void Run(bool host){
   IPAddress a;
   if(!IPAddress.TryParse(ip.Text.Trim(),out a)||!(Private(a)||a.Equals(IPAddress.Loopback))){MessageBox.Show("Enter the host's private IPv4 address.");return;}
   if(host&&!ip.Items.Contains(a.ToString())){MessageBox.Show("Choose an address of this computer.");return;}
   if(!File.Exists(Path.Combine(root,@".local\game\Doom3Reprisal\reprisal_local.pk4"))){MessageBox.Show("Run Setup.cmd first.");return;}
   var pack=new FileInfo(Path.Combine(root,@".local\game\Doom3Reprisal\reprisal.pk4"));
   if(!pack.Exists||pack.Length!=114830808){MessageBox.Show("The game data does not come from Reprisal 2.1.0. Run Setup.cmd to prepare it again. Saved games are kept.");return;}
   string args="-NoProfile -ExecutionPolicy Bypass -File \""+Path.Combine(root,"Launch.ps1")+"\" -Address "+a+" -VideoMode "+new int[]{15,13,9,20}[video.SelectedIndex]+(window.Checked?" -Windowed":"");
   if(host && save.SelectedIndex==0 && map.SelectedItem==null){
     MessageBox.Show("Choose a map from the installed game data.");return;
   }
   args+=host?" -Mode Host -RespawnHealth "+hp.Value+(ff.Checked?" -FriendlyFire":""):" -Mode Join -ProfileName player2";
   if(host && save.SelectedIndex==0)args+=" -Map "+((MapChoice)map.SelectedItem).Path;
   var world=save.SelectedItem as WorldSave;
   if(hellraiser.Checked)args+=" -Hellraiser";
   if(host && world!=null && world.Addon!=null && (world.Addon!="")!=hellraiser.Checked){
     MessageBox.Show(world.Addon!=""?"This save needs Hellraiser. Run Hellraiser.cmd and tick the box.":"This save was made without Hellraiser. Untick the box.");return;
   }
   if(host && world!=null)args+=" -WorldSave "+world.Name;
   else if(host && save.SelectedIndex>0){
     int slot=save.SelectedIndex==1 ? -2 : save.SelectedIndex-2;
     args+=" -ResumeSlot "+slot;
     string saves=Path.Combine(root,@".local\profiles\host\Doom3Reprisal\coop");
     if(!Directory.Exists(saves)||Directory.GetFiles(saves,slot<0?"transition*.dat":"transition"+slot+".dat").Length==0){MessageBox.Show("This slot has no saved map transition yet.");return;}
   }
   try{
    using(var p=Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory,@"WindowsPowerShell\v1.0\powershell.exe"),args){WorkingDirectory=root,UseShellExecute=false,CreateNoWindow=true})){
     string err="The game failed to start. Run Host.cmd or Join.cmd for details."; p.WaitForExit();if(p.ExitCode!=0){MessageBox.Show(err);return;}
    }
    Close();
   }catch(Exception e){MessageBox.Show(e.Message);}
 }
 [STAThread] static void Main(){Application.EnableVisualStyles();Application.Run(new Reprisal());}
}



