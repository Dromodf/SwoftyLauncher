//! Career rooms: the player's saved 2-player careers, what the Co-op page asks the room server for, and what a
//! career room's page says. Pure: the pages draw what these functions return.

use std::time::{Duration, Instant};

use swofty_core::online::multiplayer::types::{
    Career, MemberStage, MemberState, Phase, RoomInfo, RoomMode, RoomSettings, SessionState, SessionStep,
    StepState,
};
use swofty_i18n::{tr, trf};

use super::model::JoinStep;

/// How often the saved careers are read again while the page shows.
pub(super) const CAREERS_EVERY: Duration = Duration::from_secs(30);
/// How long an answer that career rooms aren't there stands before the page asks again.
pub(super) const CAREERS_RETRY: Duration = Duration::from_secs(60);

/// Which career a career room plays, as the Co-op page asks for it.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub(crate) enum Pick {
    #[default]
    New,
    Saved(String),
}

/// How a session module from before career rooms answers the request for the careers. Every published module
/// words a request it doesn't have this way.
const NO_SUCH_REQUEST: &str = "has no op";

/// Whether the Co-op page offers career rooms: only with a session module that knows them, as an older one
/// drops the room's mode and opens a race room.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Offer {
    /// Nothing says yet that the session module knows career rooms: the careers haven't read, or the read
    /// failed.
    Unknown,
    /// The session module is from before career rooms.
    Outdated,
    Ready,
}

/// What the Co-op page shows where its careers go.
#[derive(Debug, PartialEq, Eq)]
pub(crate) enum Listing<'a> {
    /// The first read hasn't answered yet.
    Loading,
    /// The session module is from before career rooms, so there is nothing to read them with.
    Outdated,
    /// The read was refused or failed with nothing listed: its sentence stands where the list would.
    Refused(&'a str),
    Empty,
    Careers(&'a [Career]),
}

/// The player's saved careers as the page last read them, and the career room the page last asked for.
#[derive(Debug, Default)]
pub(crate) struct Careers {
    /// Whether the careers read: `None` until the first answer, `Some(false)` from a session module or a room
    /// server that doesn't list them, or that refuses this account.
    pub(super) supported: Option<bool>,
    pub(super) list: Vec<Career>,
    /// Why the last read or delete failed.
    pub(super) error: Option<String>,
    pub(super) polling: bool,
    pub(super) at: Option<Instant>,
    /// The career being deleted.
    pub(super) deleting: Option<String>,
    /// The career the page last asked a room for.
    pub(super) pick: Pick,
    /// The career room this launcher is in had no career when it was first seen, so its career is a new one.
    pub(super) began_new: bool,
    /// The career of the room this launcher is in, as last seen.
    pub(super) room_career: Option<String>,
    /// The page asked for a career room that hasn't opened yet.
    pub(super) asked: bool,
    /// The room server's words for refusing the career room or the delete the page last asked for.
    pub(super) refused: Option<String>,
    /// The sign-in the careers were read for.
    pub(super) account: Option<String>,
}

impl Careers {
    /// Whether the careers have read at least once.
    pub(crate) fn available(&self) -> bool {
        self.supported == Some(true)
    }

    /// Whether the page offers career rooms. A session module that read the careers once knows them for as
    /// long as the launcher runs.
    pub(crate) fn offer(&self) -> Offer {
        match (self.supported, &self.error) {
            (Some(true), _) => Offer::Ready,
            (_, Some(why)) if why.contains(NO_SUCH_REQUEST) => Offer::Outdated,
            _ => Offer::Unknown,
        }
    }

    /// Keeps the careers for the sign-in `token` only: after a sign-out, or with another account signed in,
    /// they start from nothing, so no account sees another's careers or what the server told it. True when
    /// they were forgotten.
    pub(crate) fn belongs_to(&mut self, token: Option<&str>) -> bool {
        if self.account.as_deref() == token {
            return false;
        }
        *self = Self {
            account: token.map(str::to_owned),
            ..Self::default()
        };
        true
    }

    /// Whether an answer asked for with the sign-in `token` is still this account's to take.
    pub(crate) fn is_for(&self, token: &str) -> bool {
        self.account.as_deref() == Some(token)
    }

    /// What the page shows where its careers go: the careers once any are listed, else why there are none.
    pub(crate) fn listing(&self) -> Listing<'_> {
        if !self.list.is_empty() {
            return Listing::Careers(&self.list);
        }
        match (&self.error, self.supported) {
            (Some(_), _) if self.offer() == Offer::Outdated => Listing::Outdated,
            (Some(why), _) => Listing::Refused(why),
            (None, None) => Listing::Loading,
            (None, Some(_)) => Listing::Empty,
        }
    }

    /// Whether the room with `code` has one of the listed careers open.
    pub(super) fn in_room(&self, code: &str) -> bool {
        self.list
            .iter()
            .any(|c| c.room.as_deref().is_some_and(|r| r.eq_ignore_ascii_case(code)))
    }

    /// Reads the saved careers again at once.
    pub(super) fn refresh(&mut self) {
        self.at = None;
    }

    pub(super) fn due(&self, now: Instant) -> bool {
        let every = if self.available() {
            CAREERS_EVERY
        } else {
            CAREERS_RETRY
        };
        !self.polling && super::state::due(self.at, every, now)
    }

    /// Takes a read of the saved careers. An error before any list was read stands where the list would; one
    /// after it keeps the list shown and says why.
    pub(super) fn took(&mut self, result: Result<Vec<Career>, String>, now: Instant) {
        self.polling = false;
        self.at = Some(now);
        match result {
            Ok(list) => {
                self.supported = Some(true);
                self.list = list;
                self.error = None;
            }
            Err(e) => {
                if !self.available() {
                    self.supported = Some(false);
                }
                self.error = Some(e);
            }
        }
    }

    /// The settings of the room that plays `pick`: private, for two, named `name`, and naming the saved career
    /// it continues. `None` for a saved career that isn't listed or that a room has open, and for any career
    /// until the session module is known to open career rooms.
    pub(crate) fn settings(&self, name: String, pick: &Pick) -> Option<RoomSettings> {
        if self.offer() != Offer::Ready {
            return None;
        }
        let career = match pick {
            Pick::New => None,
            Pick::Saved(id) => Some(self.find(id).filter(|c| pickable(c))?.career_id.clone()),
        };
        Some(RoomSettings::career(Some(name), career))
    }

    /// The page starts a room: one it creates with `settings`, or one it joins. A career room it creates is
    /// followed until it opens.
    pub(super) fn asks(&mut self, settings: Option<&RoomSettings>) {
        let career = settings.filter(|s| s.mode == RoomMode::Career);
        self.asked = career.is_some();
        if let Some(settings) = career {
            self.pick = settings.career_id.clone().map_or(Pick::New, Pick::Saved);
        }
        self.refused = None;
    }

    /// The room server's sentence when it turned away the career room the page asked for, before the room
    /// opened: the career is open in another room by now, isn't the player's to continue, or the account has
    /// no access. The page shows it over its careers, where the player picks again, instead of a room page for
    /// a room that never was.
    pub(super) fn turned_away(&self, state: &SessionState) -> Option<String> {
        if !self.asked || state.room.is_some() || !matches!(state.phase, Phase::Failed(_)) {
            return None;
        }
        let room = state
            .steps
            .iter()
            .find(|s| s.id == "room" && s.state == StepState::Failed)?;
        let problem = room.problem.as_ref().filter(|p| p.code == REQUEST_REFUSED)?;
        Some(problem.text.clone())
    }

    /// Takes the server's refusal of the career room the page asked for, and reads the careers again: the
    /// one it was for shows the room that has it open.
    pub(super) fn refuse(&mut self, why: String) {
        self.asked = false;
        self.refused = Some(why);
        self.refresh();
    }

    /// Starts deleting a career. False while another delete runs.
    pub(super) fn begin_delete(&mut self, id: &str) -> bool {
        if self.deleting.is_some() {
            return false;
        }
        self.deleting = Some(id.to_owned());
        self.error = None;
        self.refused = None;
        true
    }

    /// Takes the answer to a delete: the career leaves the list, or the server's refusal shows over the careers
    /// until the player asks for something else, whatever the next read answers.
    pub(super) fn deleted(&mut self, id: &str, result: Result<(), String>) {
        self.deleting = None;
        match result {
            Ok(()) => {
                self.list.retain(|c| c.career_id != id);
                self.refresh();
            }
            Err(e) => self.refused = Some(e),
        }
    }

    /// Follows the room this launcher is in: whether its career is a new one. A career the room gains or loses
    /// reads the saved careers again.
    pub(super) fn saw(&mut self, state: &SessionState) {
        if state.room.is_some() {
            self.asked = false;
        }
        let Some(room) = state.room.as_ref().filter(|r| r.is_career()) else {
            return;
        };
        if room.career_id.is_none() {
            self.began_new = true;
        }
        if room.career_id != self.room_career {
            self.room_career.clone_from(&room.career_id);
            self.refresh();
        }
    }

    /// The room was left.
    pub(super) fn left(&mut self) {
        self.asked = false;
        self.began_new = false;
        self.room_career = None;
        self.refresh();
    }

    /// The saved career with `id`.
    pub(crate) fn find(&self, id: &str) -> Option<&Career> {
        self.list.iter().find(|c| c.career_id == id)
    }
}

/// The code of a room step the room server refused outright, with its own sentence.
const REQUEST_REFUSED: &str = "request_refused";

/// Whether a new room can continue `career`: not while a room has it open, as a career is played in one room
/// at a time and the room server refuses a second.
pub(crate) fn pickable(career: &Career) -> bool {
    career.room.is_none()
}

/// What the Co-op page says in place of its careers with a session module from before career rooms, in the
/// room server's words for a room such a module can't join: a headline and what to do.
pub(crate) fn outdated_lines() -> [&'static str; 2] {
    [
        tr("Co-op needs a newer session module"),
        tr("Restart the launcher to update it."),
    ]
}

/// The name of the room a player's career is played in: theirs, or "Co-op career" while their name isn't
/// known. Only the two players see it, as the room is private.
pub(crate) fn coop_room_name(player: Option<&str>) -> String {
    player.map_or_else(
        || tr("Co-op career").to_owned(),
        |name| trf!("{name}'s career", name = name),
    )
}

/// What the Co-op page says it is, under its two ways in.
pub(crate) fn coop_about() -> [&'static str; 2] {
    [
        tr(
            "Play F1 25's Two Player Career with a friend. The room is private: your partner joins with its invite code, and you both need F1 25.",
        ),
        tr("Your partner needs any addon of yours that isn't on the Addon Browser in their Library."),
    ]
}

/// The other member of `career`: its partner for the player who started it, and the player who started it for
/// its partner.
fn partner(career: &Career) -> Option<&str> {
    if career.members.len() < 2 {
        return None;
    }
    let mut others = career
        .members
        .iter()
        .filter(|m| (m.user_id == career.owner) != career.owned);
    match (others.next(), others.next()) {
        (Some(one), None) => Some(one.name.as_str()),
        _ => None,
    }
}

/// Who a saved career is with: the other member, or every member when the list doesn't tell which one that is.
pub(crate) fn career_title(career: &Career) -> String {
    if let Some(partner) = partner(career) {
        return trf!("With {partner}", partner = partner);
    }
    if career.members.len() < 2 {
        return tr("No partner yet").to_owned();
    }
    let names: Vec<&str> = career.members.iter().map(|m| m.name.as_str()).collect();
    names.join(" & ")
}

/// What the delete prompt asks for `career`.
pub(crate) fn delete_question(career: &Career) -> String {
    match partner(career) {
        Some(partner) => trf!("Delete the career with {partner}?", partner = partner),
        None => tr("Delete this career?").to_owned(),
    }
}

/// What the delete prompt warns of: the save goes for the partner too.
pub(crate) fn delete_warning(career: &Career) -> String {
    match partner(career) {
        Some(partner) => trf!(
            "Its save is deleted for you and {partner}, and can't be restored.",
            partner = partner
        ),
        None => tr("Its save is deleted and can't be restored.").to_owned(),
    }
}

/// A saved career's second line: the room that has it open, first as that is why it can't be picked, then its
/// kind when the server names it, its save and when it was last played (`now` in Unix seconds).
pub(crate) fn career_meta(career: &Career, now: u64) -> String {
    let mut parts = Vec::new();
    if let Some(code) = &career.room {
        parts.push(trf!("Open in room {code}", code = code));
    }
    if let Some(kind) = career.kind.as_deref().filter(|k| !k.trim().is_empty()) {
        parts.push(crate::ui::format::capitalised(&kind.replace('_', " ")));
    }
    if career.version > 0 {
        parts.push(trf!("Save {version}", version = career.version));
    }
    if career.updated_at > 0 {
        let when = crate::ui::format::ago(now.saturating_sub(career.updated_at) as f64);
        parts.push(trf!("Played {when}", when = when));
    }
    parts.join(" \u{00b7} ")
}

/// Whether `state` is a career room's.
pub(crate) fn is_career(state: &SessionState) -> bool {
    state.room.as_ref().is_some_and(RoomInfo::is_career)
}

/// Which career a career room plays.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) enum CareerNow {
    /// A new one that the host hasn't created in the game yet.
    New,
    /// A new one, created in this room.
    Created(String),
    /// A saved one.
    Continuing(String),
}

impl CareerNow {
    /// From the room's career and whether the room was seen without one.
    pub(crate) fn of(career_id: Option<&str>, began_new: bool) -> Self {
        match career_id {
            None => Self::New,
            Some(id) if began_new => Self::Created(id.to_owned()),
            Some(id) => Self::Continuing(id.to_owned()),
        }
    }

    pub(crate) fn id(&self) -> Option<&str> {
        match self {
            Self::New => None,
            Self::Created(id) | Self::Continuing(id) => Some(id.as_str()),
        }
    }

    pub(crate) fn title(&self) -> &'static str {
        match self {
            Self::New | Self::Created(_) => tr("New career"),
            Self::Continuing(_) => tr("Continuing a saved career"),
        }
    }

    /// Where the career stands. A saved career that the saved careers list (`listed`) is told by who it is with
    /// there, and otherwise by its id. Who creates a new one is the session's wait to say.
    pub(crate) fn detail(&self, listed: bool) -> Option<String> {
        match self {
            Self::New => Some(tr("Not created yet").to_owned()),
            Self::Created(_) => Some(tr("Created in this room").to_owned()),
            Self::Continuing(_) if listed => None,
            Self::Continuing(id) => Some(trf!("Career ID {id}", id = id)),
        }
    }
}

/// What a player does in F1 25 once a career room has started it, as the room page lists it while the game is
/// on its way: the host creates or continues the career and waits in its lobby, and the partner joins it
/// there. Once the game is up the session's wait says it ([`career_doing`]).
pub(crate) fn career_steps(host: bool, now: &CareerNow) -> Vec<JoinStep> {
    let step = |title: &str, detail: &str| JoinStep {
        title: title.to_owned(),
        detail: detail.to_owned(),
    };
    let last = match (host, now) {
        (true, CareerNow::New) => step(
            tr("Create the career"),
            tr("Then wait in its lobby until your partner joins."),
        ),
        (true, _) => step(
            tr("Continue the career"),
            tr("Pick it, then wait in its lobby until your partner joins."),
        ),
        (false, CareerNow::New) => step(
            tr("Join the host's career"),
            tr("It shows up once the host has created it. Create your driver if F1 25 asks."),
        ),
        (false, _) => step(
            tr("Join the host's career"),
            tr("Pick it while the host waits in its lobby, and create your driver if F1 25 asks."),
        ),
    };
    vec![
        step(
            tr("Wait for F1 25"),
            tr("It starts for the room by itself and stops on its main menu."),
        ),
        step(
            tr("Open Two Player Career"),
            tr("On the main menu, open Career, then Two Player Career."),
        ),
        last,
    ]
}

/// What the Co-op page's join popup says the game does: it stops on the main menu, where the player opens the
/// mode.
pub(crate) fn career_code_hint() -> &'static str {
    tr("F1 25 starts for the room. On its main menu you open Career, then Two Player Career.")
}

/// A step's title in a career room, where it differs from a race room's: the game is in the room's session once
/// it is in the career. The title names where the step ends, as the session's wait says how to get there.
pub(crate) fn career_step_title(id: &str) -> Option<&'static str> {
    (id == "lobby").then(|| tr("Enter the career"))
}

/// How the session's wait in a career room begins while the player is to open the career in the game.
const WAIT_OPENS: &str = "open two player career in f1 25 and ";
/// How it ends while the partner waits for the host's game.
const WAIT_HOST: [&str; 2] = [" to open the lobby", " to create the career"];

fn asks_for_the_career(wait: &str) -> bool {
    wait.to_lowercase().starts_with(WAIT_OPENS)
}

fn waits_for_the_host(wait: &str) -> bool {
    let wait = wait.trim().trim_end_matches('.');
    WAIT_HOST.iter().any(|end| wait.ends_with(end))
}

/// What a career room's step is doing, where it differs from a race room's. `wait` is the session's own line
/// for the step. On the lobby step it says what the player does in the game or who the room waits for, so it
/// is the step's live status, and so is a partner's wait for the host before their game starts.
pub(crate) fn career_doing(id: &str, state: StepState, wait: Option<&str>) -> Option<String> {
    match (id, state) {
        ("lobby", StepState::Done) => Some(tr("In Two Player Career").to_owned()),
        ("lobby", _) => Some(wait.map_or_else(
            || tr("Getting F1 25 ready for the career").to_owned(),
            str::to_owned,
        )),
        ("build", StepState::Active) => wait.filter(|w| waits_for_the_host(w)).map(str::to_owned),
        _ => None,
    }
}

/// What the page adds under a career room's `wait` on its lobby step, so the two read as one instruction:
/// where the mode is and what comes after it when the wait asks the player to open it, and what follows a
/// wait for the host. Neither sends the player to the main menu, where a game that was in the career leaves
/// the room.
pub(crate) fn career_wait_lines(id: &str, wait: &str, host: bool) -> Vec<&'static str> {
    if id != "lobby" {
        return Vec::new();
    }
    if asks_for_the_career(wait) {
        return vec![
            tr("Two Player Career is under Career."),
            if host {
                tr("Wait in the career's lobby until your partner joins.")
            } else {
                tr("Create your driver if F1 25 asks.")
            },
        ];
    }
    if waits_for_the_host(wait) {
        return vec![tr("You join the career in F1 25 after that.")];
    }
    Vec::new()
}

/// A member's word in a career room. A game in the room's session is in the career, or in the game's mode
/// while the room has no career yet (`created`). Out of it the word says only whether F1 25 is open, where a
/// race room's speaks of starting and loading: a partner's game starts once the host is in the career, and a
/// game sits on its menus for as long as its player takes.
pub(crate) fn career_member_word(m: &MemberState, created: bool) -> Option<&'static str> {
    if !m.connected {
        return None;
    }
    Some(match m.stage? {
        MemberStage::InLobby if created => tr("In the career"),
        MemberStage::InLobby => tr("In Two Player Career"),
        MemberStage::Loading => tr("In F1 25"),
        MemberStage::Starting => tr("Not in F1 25 yet"),
    })
}

/// Whether a career room's step list leaves `step` out: the race step, which only a host's race button moves,
/// unless it carries a problem.
pub(crate) fn skips_step(step: &SessionStep) -> bool {
    step.id == "race" && step.state != StepState::Failed && !step.warns()
}

/// Whether a career room's step shows the session's own line. The lobby step's line is the session's wait,
/// which says what to do in the game. A line about a LAN lobby is a race room's, which a career room's game
/// never shows, so it stays only with what stopped the step or what it warns of.
pub(crate) fn keeps_detail(step: &SessionStep) -> bool {
    step.id != "lobby"
        || step.state == StepState::Failed
        || step.warns()
        || step.detail.as_deref().is_none_or(|d| !d.contains("LAN"))
}

/// Whether what the player does in F1 25 is still ahead: the session hasn't reached its lobby step, from
/// where its own wait says what to do. A session without steps is told by its phase.
fn game_ahead(state: &SessionState) -> bool {
    match state.steps.iter().find(|s| s.id == "lobby") {
        Some(step) => matches!(step.state, StepState::Pending | StepState::Unknown),
        None => !matches!(state.phase, Phase::InLobby | Phase::Racing),
    }
}

/// What a career room's page says about its career.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) struct CareerCard {
    pub(crate) title: &'static str,
    /// Where the career stands, then who it is with and how far it is once the saved careers list it.
    pub(crate) lines: Vec<String>,
    /// What the player does in F1 25 once it is up. Empty from then on, when the session's wait says it.
    pub(crate) steps: Vec<JoinStep>,
}

impl CareerCard {
    /// `None` outside a career room and once the room is over. `now` is in Unix seconds.
    pub(crate) fn of(state: &SessionState, careers: &Careers, now: u64) -> Option<Self> {
        let room = state
            .room
            .as_ref()
            .filter(|r| r.is_career() && !state.phase.is_over())?;
        let career = CareerNow::of(room.career_id.as_deref(), careers.began_new);
        let saved = career.id().and_then(|id| careers.find(id)).map(|listed| {
            // The room that has it open is this one.
            let here = Career {
                room: None,
                ..listed.clone()
            };
            let title = career_title(&here);
            match career_meta(&here, now) {
                meta if meta.is_empty() => title,
                meta => format!("{title} \u{00b7} {meta}"),
            }
        });
        let lines = career.detail(saved.is_some()).into_iter().chain(saved).collect();
        Some(Self {
            title: career.title(),
            lines,
            steps: if game_ahead(state) {
                career_steps(state.host, &career)
            } else {
                Vec::new()
            },
        })
    }
}
