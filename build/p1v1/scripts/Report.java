import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import java.io.*;
public class Report extends GhidraScript {
 public void run() throws Exception {
  DecompInterface di=new DecompInterface();
  di.openProgram(currentProgram);
  try(PrintWriter out=new PrintWriter(new File(getScriptArgs()[0],currentProgram.getName()+".txt"))){
   for(var f:currentProgram.getFunctionManager().getFunctions(true)){
    out.println("// "+f.getEntryPoint());
    var res=di.decompileFunction(f,15,monitor);
    if(res.decompileCompleted())out.println(res.getDecompiledFunction().getC());
    else out.println("// skipped "+res.getErrorMessage());
   }
  } finally {di.dispose();}
 }
}
