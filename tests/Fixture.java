import java.util.Scanner;

public class Fixture {
    public static void main(String[] args) {
        System.out.println("Fixture online " + String.join(" ", args));
        Scanner input = new Scanner(System.in);
        while (input.hasNextLine()) {
            String line = input.nextLine();
            if (line.equals("stop")) return;
            System.out.println(line);
        }
    }
}
