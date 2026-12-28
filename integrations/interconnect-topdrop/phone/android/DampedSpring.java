package lab.magiccalendar;

/** Analytic damped spring. Position and velocity survive a change of target. */
final class DampedSpring {
    private final double stiffness;
    private final double dampingRatio;
    private double position;
    private double velocity;
    private double target;

    DampedSpring(float initial, float stiffness, float dampingRatio) {
        this.position = initial;
        this.target = initial;
        this.stiffness = stiffness;
        this.dampingRatio = dampingRatio;
    }

    float value() { return (float) position; }
    float velocity() { return (float) velocity; }
    float target() { return (float) target; }

    void target(float value) {
        target = value;
    }

    void snapTo(float value) {
        position = target = value;
        velocity = 0;
    }

    void advance(double seconds) {
        if (seconds <= 0) return;
        double frequency = Math.sqrt(stiffness);
        double offset = position - target;
        double nextOffset;
        if (dampingRatio >= 1) {
            double b = velocity + frequency * offset;
            double decay = Math.exp(-frequency * seconds);
            nextOffset = (offset + b * seconds) * decay;
            velocity = (b - frequency * (offset + b * seconds)) * decay;
        } else {
            double decayRate = dampingRatio * frequency;
            double dampedFrequency = frequency * Math.sqrt(1 - dampingRatio * dampingRatio);
            double b = (velocity + decayRate * offset) / dampedFrequency;
            double cosine = Math.cos(dampedFrequency * seconds);
            double sine = Math.sin(dampedFrequency * seconds);
            double decay = Math.exp(-decayRate * seconds);
            double wave = offset * cosine + b * sine;
            nextOffset = wave * decay;
            velocity = (-decayRate * wave
                + dampedFrequency * (b * cosine - offset * sine)) * decay;
        }
        position = target + nextOffset;
    }

    boolean settled() {
        return Math.abs(position - target) < 0.0005 && Math.abs(velocity) < 0.005;
    }
}
