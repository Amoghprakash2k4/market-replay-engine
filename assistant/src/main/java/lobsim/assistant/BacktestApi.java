package lobsim.assistant;

import java.net.URI;
import java.time.Duration;
import java.util.Map;
import java.util.function.Function;
import org.springframework.boot.http.client.ClientHttpRequestFactoryBuilder;
import org.springframework.boot.http.client.HttpClientSettings;
import org.springframework.http.MediaType;
import org.springframework.stereotype.Component;
import org.springframework.web.client.ResourceAccessException;
import org.springframework.web.client.RestClient;
import org.springframework.web.client.RestClientResponseException;
import org.springframework.web.util.UriBuilder;
import tools.jackson.databind.JsonNode;

/**
 * The Python API. It has its own timeouts: the properties spring.http.clients.* would also hold for
 * a local model, which may think for much longer.
 */
@Component
public class BacktestApi {

    /** The API understood the request and refused it. The model may correct its mistake. */
    public static class Refused extends RuntimeException {
        public Refused(String message) {
            super(message);
        }
    }

    private static final Duration CONNECT_TIMEOUT = Duration.ofSeconds(2);
    private final RestClient client;

    public BacktestApi(RestClient.Builder builder, AssistantProperties properties) {
        var timeouts = HttpClientSettings.defaults()
                .withTimeouts(CONNECT_TIMEOUT, properties.backtesterTimeout());
        this.client = builder.baseUrl(properties.backtesterUrl().toString())
                .requestFactory(ClientHttpRequestFactoryBuilder.detect().build(timeouts))
                .build();
    }

    public JsonNode get(Function<UriBuilder, URI> uri) {
        return call(client.get().uri(uri));
    }

    public JsonNode post(String path, Map<String, Object> body) {
        return call(client.post().uri(path).contentType(MediaType.APPLICATION_JSON).body(body));
    }

    private JsonNode call(RestClient.RequestHeadersSpec<?> request) {
        try {
            return request.retrieve().body(JsonNode.class);
        } catch (RestClientResponseException error) {
            if (error.getStatusCode().is4xxClientError()) {
                throw new Refused(error.getResponseBodyAsString());
            }
            throw new BacktesterException.Unavailable(error);
        } catch (ResourceAccessException error) {  // No connection, or a timeout.
            throw new BacktesterException.Unavailable(error);
        }
    }
}
