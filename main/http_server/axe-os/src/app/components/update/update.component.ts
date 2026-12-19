import { ChangeDetectionStrategy, Component, ViewChild } from '@angular/core';
import { Observable, switchMap, shareReplay, timer, distinctUntilChanged, finalize, catchError, EMPTY } from 'rxjs';
import { HttpErrorResponse, HttpEventType } from '@angular/common/http';
import { ToastrService } from '@openng/ngx-toastr';
import { FileUploadHandlerEvent, FileUpload } from '@openng/optimus-ui/fileupload';
import { LoadingService } from 'src/app/services/loading.service';
import { SystemApiService } from 'src/app/services/system.service';

const RELEASES_URL = 'https://commons.fjord.host/chauvecrane2/ESP-Miner-bdlglua/releases';

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-update',
  templateUrl: './update.component.html',
  styleUrls: ['./update.component.scss']
})
export class UpdateComponent {

  public firmwareUpdateProgress: number | null = null;
  public websiteUpdateProgress: number | null = null;

  public readonly releasesUrl = RELEASES_URL;

  public info$: Observable<any>;

  @ViewChild('firmwareUpload') firmwareUpload!: FileUpload;
  @ViewChild('websiteUpload') websiteUpload!: FileUpload;

  constructor(
    private systemService: SystemApiService,
    private toastrService: ToastrService,
    private loadingService: LoadingService,
  ) {
    this.info$ = timer(0, 5000).pipe(
      switchMap(() => this.systemService.getInfo().pipe(catchError(() => EMPTY))),
      distinctUntilChanged((prev, curr) => JSON.stringify(prev) === JSON.stringify(curr)),
      shareReplay({ refCount: true, bufferSize: 1 })
    );
  }

  otaUpdate(event: FileUploadHandlerEvent) {
    this.upload(event, 'esp-miner.bin');
  }

  otaWWWUpdate(event: FileUploadHandlerEvent) {
    this.upload(event, 'www.bin');
  }

  private upload(event: FileUploadHandlerEvent, expected: 'esp-miner.bin' | 'www.bin') {
    const file = event.files[0];
    const web = expected === 'www.bin';
    (web ? this.websiteUpload : this.firmwareUpload).clear();
    if (!file || file.name !== expected || !file.size) {
      this.toastrService.error(`Select a non-empty ${expected} file.`);
      return;
    }
    if (this.websiteUpdateProgress !== null || this.firmwareUpdateProgress !== null) return;
    const progress = web ? 'websiteUpdateProgress' : 'firmwareUpdateProgress';
    this[progress] = 0;
    const request = web ? this.systemService.performWWWOTAUpdate(file) : this.systemService.performOTAUpdate(file);
    request.pipe(
      this.loadingService.lockUIUntilComplete(),
      finalize(() => { this[progress] = null; })
    ).subscribe({
      next: (result) => {
        if (result.type === HttpEventType.UploadProgress) {
          this[progress] = Math.min(100, Math.floor(100 * result.loaded / (result.total || file.size)));
        } else if (result.type === HttpEventType.Response && result.ok) {
          if (web) {
            this.toastrService.success('AxeOS installed. Reloading the interface…');
            setTimeout(() => window.location.reload(), 2000);
          } else {
            this.toastrService.success('Firmware verified. The miner is restarting.');
          }
        }
      },
      error: (err: HttpErrorResponse) => {
        const detail = typeof err.error === 'string' ? err.error : err.error?.message;
        this.toastrService.error(detail || err.message || 'Update failed. Check the connection and retry.');
      }
    });
  }
}
