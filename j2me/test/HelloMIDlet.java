import javax.microedition.midlet.MIDlet;
import javax.microedition.lcdui.Canvas;
import javax.microedition.lcdui.Display;
import javax.microedition.lcdui.Displayable;
import javax.microedition.lcdui.Font;
import javax.microedition.lcdui.Graphics;

/* Smoke test for the PC J2ME player: draws a moving square, reacts to the keypad and
 * uses the standard MIDP classes only, so a failure here is a runtime failure, not a
 * game-specific one. */
public class HelloMIDlet extends MIDlet {
    private HelloCanvas canvas;

    protected void startApp() {
        canvas = new HelloCanvas();
        Display.getDisplay(this).setCurrent(canvas);
        canvas.startLoop();
    }

    protected void pauseApp() {}
    protected void destroyApp(boolean unconditional) {}
}

class HelloCanvas extends Canvas implements Runnable {
    private int x = 20, y = 40, dx = 3, dy = 2;
    private int frames;
    private volatile boolean running = true;

    void startLoop() {
        Thread t = new Thread(this);
        t.start();
    }

    public void run() {
        while (running) {
            x += dx;
            y += dy;
            if (x < 0 || x > getWidth() - 16) dx = -dx;
            if (y < 24 || y > getHeight() - 20) dy = -dy;
            frames++;
            repaint();
            try { Thread.sleep(40); } catch (InterruptedException e) {}
        }
    }

    protected void paint(Graphics g) {
        g.setColor(0x102040);
        g.fillRect(0, 0, getWidth(), getHeight());
        g.setColor(0x00FF00);
        g.fillRect(x, y, 16, 16);
        g.setColor(0xFFFFFF);
        Font f = Font.getDefaultFont();
        g.drawString("MasstelOS J2ME", 6, 4, Graphics.TOP | Graphics.LEFT);
        g.drawString("frame " + frames, 6, getHeight() - f.getHeight() - 4,
                    Graphics.TOP | Graphics.LEFT);
        g.setColor(0xFFFF00);
        g.drawLine(0, getHeight() - 16, getWidth(), getHeight() - 16);
    }

    protected void keyPressed(int keyCode) {
        int action = getGameAction(keyCode);
        if (action == UP) dy = -2;
        else if (action == DOWN) dy = 2;
        else if (action == LEFT) dx = -3;
        else if (action == RIGHT) dx = 3;
        else if (action == FIRE) { dx = -dx; dy = -dy; }
        repaint();
    }
}
