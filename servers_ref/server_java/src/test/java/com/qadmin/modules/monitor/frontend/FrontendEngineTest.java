package com.qadmin.modules.monitor.frontend;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.util.*;
import java.nio.file.Files;
import java.nio.file.Path;
import com.fasterxml.jackson.databind.node.ObjectNode;
import org.mockito.ArgumentCaptor;
import org.junit.jupiter.api.Test;
import org.springframework.data.redis.core.StringRedisTemplate;
import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;

class FrontendEngineTest {
  final ObjectMapper mapper=new ObjectMapper();
  final FrontendEngine.Store store=mock(FrontendEngine.Store.class);
  final FrontendEngine engine=new FrontendEngine(mapper,mock(FrontendEngine.Ch.class),store,mock(StringRedisTemplate.class),new FrontendEngine.Keys("a","b","c","d","e","f","g","h","i"));
  String batch(long now){return "{\"project\":\"qadmin\",\"app\":\"admin\",\"environment\":\"production\",\"release\":\"test\",\"sessionId\":\"s1\",\"events\":[{\"id\":\"a1\",\"occurredAt\":"+now+",\"updatedAt\":"+now+",\"metric\":\"INP\",\"value\":100,\"sampleClass\":\"baseline\",\"sampleRate\":1,\"route\":\"/accounts\",\"device\":\"desktop\",\"browser\":\"Chrome\"}]}";}
  @Test void strictWireValidation(){long now=System.currentTimeMillis();assertEquals(1,engine.validateBatch(engine.parse(batch(now)),now).path("events").size());for(String input:List.of(batch(now).replace("\"value\":100","\"value\":null"),batch(now).replace("\"baseline\"","[\"baseline\"]"),batch(now).replace("/accounts","/accounts?token=secret"),batch(now-30L*86400000))){assertThrows(FrontendEngine.Failure.class,()->engine.validateBatch(engine.parse(input),now));}}
  @Test void originAndConfig(){var config=engine.config(true);assertTrue(engine.allowed(config,"qadmin","https://example.test","https://example.test"));assertFalse(engine.allowed(config,"qadmin","null","https://example.test"));assertFalse(engine.allowed(config,"qadmin","https://evil.test","https://example.test"));assertThrows(FrontendEngine.Failure.class,()->engine.validateConfig(engine.parse("{}")));}
  @Test void boundedQuery(){assertEquals("1000",FrontendEngine.query(Map.of("limit","1000")).get("limit"));for(var q:List.of(Map.of("limit","1001"),Map.of("pageSize","-1"),Map.of("hours","4321"),Map.of("order","DROP")))assertThrows(FrontendEngine.Failure.class,()->FrontendEngine.query(q));}
  @Test void weightedHistogram(){double b=1+Math.floor(Math.log1p(10)/Math.log(1.01));double p=FrontendEngine.quantile(new ArrayList<>(List.of(new double[]{b,99},new double[]{1+Math.floor(Math.log1p(1000)/Math.log(1.01)),1})),.95,1000,"INP");assertTrue(p>=10&&p<=10.11);assertEquals(0,FrontendEngine.quantile(new ArrayList<>(List.of(new double[]{0,20})),.75,0,"INP"));}
  @Test void sharedCanonicalNumbersAndDurableIntegerPolicy() throws Exception {
    var fixture=mapper.readTree(Files.readString(Path.of("../../tests/fixtures/frontend_observability/canonical_numbers.json")));
    for(var item:fixture.path("cases"))assertEquals(item.path("canonical").asText(),FrontendEngine.canonicalNumber(item.path("input").asDouble()),item.path("name").asText());
    var signature=fixture.path("signatureCase");var input=signature.path("config");
    assertTrue(input.path("alerts").path("windowMinutes").isFloatingPointNumber(),"fixture must exercise floating JSON integers");
    var saved=engine.saveConfig(input);ArgumentCaptor<String> captured=ArgumentCaptor.forClass(String.class);verify(store).saveConfig(captured.capture());
    var persisted=mapper.readTree(captured.getValue());
    for(String name:List.of("windowMinutes","minSamples","consecutiveWindows")){
      assertTrue(saved.path("alerts").path(name).isIntegralNumber(),name+" response normalized");
      assertTrue(persisted.path("alerts").path(name).isIntegralNumber(),name+" database JSON normalized");
      assertEquals(input.path("alerts").path(name).asLong(),persisted.path("alerts").path(name).asLong());
    }
    assertEquals(input.path("alerts").path("thresholds"),saved.path("alerts").path("thresholds"),"threshold precision unchanged");
    when(store.config()).thenReturn(captured.getValue());assertEquals(saved,engine.config(true));
    assertEquals(signature.path("expectedSignature").asText(),FrontendEngine.configSignature(saved));
    assertEquals(signature.path("expectedSha256").asText(),FrontendEngine.hash(FrontendEngine.configSignature(saved)));
    String stateRound=FrontendEngine.stateRound(saved,signature.path("windowIndex").asLong());
    assertEquals(signature.path("expectedStateRound").asText(),stateRound);
    assertEquals(signature.path("expectedDataRound").asText(),stateRound+":"+signature.path("dataRevision").asText());
  }
  @Test void wireNormalizationDropsUnknownAndDefaultsOptionalNulls(){
    long now=System.currentTimeMillis();ObjectNode input=(ObjectNode)engine.parse(batch(now));input.put("unexpected","secret");
    ObjectNode event=(ObjectNode)input.path("events").get(0);event.put("project","wrong-envelope");event.put("unknown","secret");
    for(String field:List.of("action","requestId","traceId","pageSize","status","durationParts","attribution","capabilities"))event.putNull(field);
    var normalized=engine.validateBatch(input,now);var row=normalized.path("events").get(0);
    assertFalse(normalized.has("unexpected"));assertFalse(row.has("project"));assertFalse(row.has("unknown"));
    assertEquals("",row.path("action").asText());assertTrue(row.path("pageSize").isIntegralNumber());assertEquals(0,row.path("pageSize").asInt());
    assertTrue(row.path("durationParts").isObject());assertTrue(row.path("attribution").isObject());assertTrue(row.path("capabilities").isArray());
  }
}
