package lobsim.assistant;

import com.sun.net.httpserver.HttpServer;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.Executors;

/** Stands in for the Python API, over real HTTP. */
class FakeBacktester implements AutoCloseable {

    private record Reply(int status, String body) {}

    private final HttpServer server;
    private final Map<String, List<Reply>> replies = new HashMap<>();
    final List<String> requests = Collections.synchronizedList(new ArrayList<>());
    final Set<String> keys = Collections.synchronizedSet(new TreeSet<>());
    volatile long delayMillis;

    FakeBacktester() throws IOException {
        server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        server.setExecutor(Executors.newVirtualThreadPerTaskExecutor());
        server.createContext("/", exchange -> {
            String request = exchange.getRequestMethod() + " " + exchange.getRequestURI();
            String body = new String(exchange.getRequestBody().readAllBytes(), StandardCharsets.UTF_8);
            requests.add(body.isEmpty() ? request : request + " " + body);
            for (String header : List.of("x-goog-api-key", "Authorization")) {
                keys.addAll(exchange.getRequestHeaders().getOrDefault(header, List.of()));
            }
            sleep(delayMillis);
            Reply reply = next(request);
            byte[] bytes = reply.body().getBytes(StandardCharsets.UTF_8);
            exchange.getResponseHeaders().add("Content-Type", "application/json");
            exchange.sendResponseHeaders(reply.status(), bytes.length);
            exchange.getResponseBody().write(bytes);
            exchange.close();
        });
        server.start();
    }

    private synchronized Reply next(String request) {
        List<Reply> list = replies.get(request);
        if (list == null) {
            return new Reply(404, "{\"detail\": \"unexpected: " + request + "\"}");
        }
        return list.size() > 1 ? list.removeFirst() : list.getFirst();
    }

    /** Several replies to one request come in order, and the last one repeats. */
    synchronized void on(String request, int status, String body) {
        replies.computeIfAbsent(request, r -> new ArrayList<>()).add(new Reply(status, body));
    }

    synchronized void reset() {
        replies.clear();
        requests.clear();
        delayMillis = 0;
    }

    String url() {
        return "http://127.0.0.1:" + server.getAddress().getPort();
    }

    private static void sleep(long millis) {
        try {
            Thread.sleep(millis);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    @Override
    public void close() {
        server.stop(0);
    }
}
