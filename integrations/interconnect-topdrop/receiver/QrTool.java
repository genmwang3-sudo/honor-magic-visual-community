import com.google.zxing.BarcodeFormat;
import com.google.zxing.EncodeHintType;
import com.google.zxing.qrcode.QRCodeWriter;
import com.google.zxing.common.BitMatrix;
import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.charset.StandardCharsets;
import java.util.Map;

public final class QrTool {
    public static void main(String[] args) throws Exception {
        String text=Files.readString(Path.of(args[0]),StandardCharsets.UTF_8).trim();
        BitMatrix matrix=new QRCodeWriter().encode(text,BarcodeFormat.QR_CODE,720,720,
            Map.of(EncodeHintType.CHARACTER_SET,"UTF-8",EncodeHintType.MARGIN,4));
        BufferedImage image=new BufferedImage(720,720,BufferedImage.TYPE_INT_RGB);
        for(int y=0;y<720;y++) for(int x=0;x<720;x++) image.setRGB(x,y,matrix.get(x,y)?0x000000:0xffffff);
        ImageIO.write(image,"png",new File(args[1]));
    }
}
