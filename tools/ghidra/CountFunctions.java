// Smoke test: report what Ghidra found in the analysed program.
import ghidra.app.script.GhidraScript;

public class CountFunctions extends GhidraScript {
    @Override
    public void run() throws Exception {
        println("[count] language=" + currentProgram.getLanguageID()
            + " functions=" + currentProgram.getFunctionManager().getFunctionCount()
            + " min=" + currentProgram.getMinAddress() + " max=" + currentProgram.getMaxAddress());
    }
}
