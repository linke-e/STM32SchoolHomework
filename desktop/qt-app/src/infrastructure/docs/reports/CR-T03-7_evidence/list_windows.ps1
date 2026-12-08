Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$root=[System.Windows.Automation.AutomationElement]::RootElement
$all=$root.FindAll([System.Windows.Automation.TreeScope]::Children,[System.Windows.Automation.Condition]::TrueCondition)
$names=@()
foreach($e in $all){ try { $n=$e.Current.Name; if($n){ $names += $n } } catch {} }
$names | Select-Object -First 60