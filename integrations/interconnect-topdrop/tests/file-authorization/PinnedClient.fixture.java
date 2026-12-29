package lab.magiccalendar;
import org.json.JSONObject;
import javax.net.ssl.HttpsURLConnection;
import java.io.*;
import java.nio.charset.StandardCharsets;
/** Only connection creation is a fake platform boundary. Control exchange/read/hex are production code. */
final class PinnedClient {
    static HttpsURLConnection open(JSONObject pair,String route,String token)throws Exception{
        return FileAuthorizationChecks.peer.open(pair,route,token);
    }
@@PINNED_FAILURE@@
@@PINNED_HEX@@
@@PINNED_READ@@
@@PINNED_EXCHANGE@@
}
