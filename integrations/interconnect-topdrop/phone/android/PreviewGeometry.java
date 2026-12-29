package lab.magiccalendar;

/** Computes the size of an oriented preview that fills the viewport without stretching. */
final class PreviewGeometry {
    final int width;
    final int height;

    private PreviewGeometry(int width, int height) {
        this.width = width;
        this.height = height;
    }

    static PreviewGeometry fill(int viewportWidth, int viewportHeight, int frameWidth, int frameHeight, int rotation) {
        boolean quarterTurn = rotation % 180 != 0;
        int orientedWidth = quarterTurn ? frameHeight : frameWidth;
        int orientedHeight = quarterTurn ? frameWidth : frameHeight;
        double scale = Math.max((double) viewportWidth / orientedWidth, (double) viewportHeight / orientedHeight);
        return new PreviewGeometry((int) Math.ceil(orientedWidth * scale), (int) Math.ceil(orientedHeight * scale));
    }

    static double sizeScore(int viewportWidth, int viewportHeight, int frameWidth, int frameHeight, int rotation) {
        if (viewportWidth <= 0 || viewportHeight <= 0) return Math.abs(frameWidth - 960) / 960.0;
        PreviewGeometry preview = fill(viewportWidth, viewportHeight, frameWidth, frameHeight, rotation);
        double overscan = Math.max((double) preview.width / viewportWidth, (double) preview.height / viewportHeight);
        return Math.log(overscan) + Math.abs(frameWidth - 960) / 9600.0;
    }
}
