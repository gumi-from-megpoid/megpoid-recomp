// Decompile the functions containing the given addresses, and with "callers:ADDR" those that
// refer to ADDR. Output goes to the file named first.
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import java.io.PrintWriter;
import java.util.LinkedHashSet;

public class Decompile extends GhidraScript {
    public void run() throws Exception {
        String[] args = getScriptArgs();
        LinkedHashSet<Function> wanted = new LinkedHashSet<>();
        try (PrintWriter out = new PrintWriter(args[0])) {
            for (int i = 1; i < args.length; i++) {
                boolean callers = args[i].startsWith("callers:");
                Address a = toAddr(Long.parseLong(callers ? args[i].substring(8) : args[i], 16));
                if (callers) {
                    for (Reference r : getReferencesTo(a)) {
                        Function f = getFunctionContaining(r.getFromAddress());
                        out.println("// " + a + " used at " + r.getFromAddress() + " in " + f);
                        if (f != null) wanted.add(f);
                    }
                    continue;
                }
                Function f = getFunctionContaining(a);
                if (f == null) f = createFunction(a, null);
                if (f == null) out.println("// no function at " + a); else wanted.add(f);
            }
            DecompInterface d = new DecompInterface();
            d.openProgram(currentProgram);
            for (Function f : wanted) {
                DecompileResults r = d.decompileFunction(f, 60, monitor);
                out.println("\n// ==== " + f.getEntryPoint() + " " + f.getName());
                out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// " + r.getErrorMessage());
            }
        }
    }
}
