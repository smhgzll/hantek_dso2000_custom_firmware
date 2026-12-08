/* hello: a card on the web page's Info tab that asks the plugin's own SCPI
 * commands (docs/PLUGINS.md#the-web-page) */
dsomod.register({
  card: {
    title: "Hello",
    html: '<p><input class="hello-name" placeholder="a name" maxlength="40"> <button class="btn sm hello-go">Greet</button> ' +
          '<button class="btn sm hello-ev">Events</button></p><p class="note hello-out"></p>',
    init(el) {
      const out = el.querySelector(".hello-out");
      const ask = async cmd => { try { out.textContent = await dsomod.scpi(cmd); } catch (e) { out.textContent = e.message; } };
      el.querySelector(".hello-go").addEventListener("click", () =>
        ask(":PLUGin:HELLO:GREET? " + el.querySelector(".hello-name").value.replace(/[^\w .-]/g, "")));
      el.querySelector(".hello-ev").addEventListener("click", async () => {
        try { out.textContent = (await dsomod.scpi(":PLUG:HELLO:EVENTS?")) + " events, the last: " + (await dsomod.scpi(":PLUG:HELLO:LAST?")); }
        catch (e) { out.textContent = e.message; }
      });
    },
  },
});
