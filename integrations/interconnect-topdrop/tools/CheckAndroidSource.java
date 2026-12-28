import java.nio.file.*;
import java.util.*;
import javax.tools.*;
import com.sun.source.util.JavacTask;

/** Read-only parse/type analysis. Does not call generate() or emit APK/classes. */
public class CheckAndroidSource {
    public static void main(String[] args)throws Exception {
        JavaCompiler compiler=ToolProvider.getSystemJavaCompiler();
        DiagnosticCollector<JavaFileObject> diagnostics=new DiagnosticCollector<>();
        try(StandardJavaFileManager manager=compiler.getStandardFileManager(diagnostics,null,null);
            var listing=Files.list(Path.of(args[0]))){
            var paths=listing.filter(p->p.toString().endsWith(".java")).toList();
            var sources=manager.getJavaFileObjectsFromPaths(paths);
            var options=List.of("--release","17","-proc:none","-encoding","UTF-8","-classpath",args[1]+java.io.File.pathSeparator+args[2]);
            JavacTask task=(JavacTask)compiler.getTask(null,manager,diagnostics,options,null,sources);
            task.parse();task.analyze();
            long errors=diagnostics.getDiagnostics().stream().filter(d->d.getKind()==Diagnostic.Kind.ERROR).peek(System.err::println).count();
            if(errors>0)System.exit(1);
            System.out.println("Android syntax/type diagnostics passed for "+paths.size()+" source files. No classes or APK emitted.");
        }
    }
}
