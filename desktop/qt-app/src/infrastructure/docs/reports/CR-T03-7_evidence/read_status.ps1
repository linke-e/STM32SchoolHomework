Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$root=[System.Windows.Automation.AutomationElement]::RootElement
$all=$root.FindAll([System.Windows.Automation.TreeScope]::Children,[System.Windows.Automation.Condition]::TrueCondition)
$win=$null
foreach($e in $all){ try { if($e.Current.Name -like '*STM32*'){ $win=$e; break } } catch {} }
if(-not $win){ 'WINDOW_NOT_FOUND'; exit 1 }
$textCond=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::Text)
$texts=$win.FindAll([System.Windows.Automation.TreeScope]::Descendants,$textCond)
$out=@()
foreach($t in $texts){ try { $n=$t.Current.Name; if($n -and ($n -match '收 |入库|失败')){ $out += $n } } catch {} }
$out | Select-Object -Unique | Select-Object -First 10